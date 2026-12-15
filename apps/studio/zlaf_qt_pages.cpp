#include "zlaf_qt_pages.hpp"
#include "zlaf_qt_encoder_log.hpp"
#include "zlaf_qt_hydrator.hpp"
#include "zlaf_qt_ui_guard.hpp"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPixmap>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>

namespace zlaf::qt {

namespace {

QString sanitize_filename_part(const QString &raw) {
    char buf[160]{};
    const QByteArray u8 = raw.toUtf8();
    if (zlaf_sanitize_path_component(u8.constData(), buf, sizeof(buf)) == ZLAF_OK && buf[0] != '\0') {
        return QString::fromUtf8(buf);
    }
    QString s = raw.trimmed();
    static const QRegularExpression bad_chars(QStringLiteral(R"([<>:"/\\|?*\x00-\x1F])"));
    s.replace(bad_chars, QStringLiteral("_"));
    while (s.endsWith(QLatin1Char('.')) || s.endsWith(QLatin1Char(' '))) {
        s.chop(1);
    }
    return s.trimmed();
}

void attach_encoder_log_events(zlaf_encode_options_t &opts, MediaController *media) {
    if (!media) return;
    EncoderLogSink *sink = media->encoder_log_sink();
    if (!sink) return;
    opts.event_cb = &EncoderLogSink::event_trampoline;
    opts.event_user_data = sink;
}

QString cd_album_subfolder_name(const QString &album, const QString &disc_id, int disc_number, int disc_total) {
    QString base = sanitize_filename_part(album);
    if (base.isEmpty()) {
        if (!disc_id.trimmed().isEmpty()) {
            base = QStringLiteral("Unknown Album (%1)").arg(sanitize_filename_part(disc_id));
        } else {
            base = QStringLiteral("Unknown Album (%1)")
                       .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
        }
    }
    if ((disc_number > 1 || disc_total > 1) &&
        !base.contains(QStringLiteral("Disc"), Qt::CaseInsensitive)) {
        base += QStringLiteral(" (Disc %1)").arg(std::max(1, disc_number));
    }
    return base;
}

bool sidecar_cover_art_enabled(QSettings *settings) {
    if (!settings) return false;
    return settings->value(QStringLiteral("conversion/sidecar_cover_art"), false).toBool();
}

QString cd_rip_track_filename(int track_num, bool is_7zlaf, const QString &title) {
    const QString ext = is_7zlaf ? QStringLiteral(".7ZLAF") : QStringLiteral(".wav");
    const QString clean_title = sanitize_filename_part(title);
    if (!clean_title.isEmpty()) {
        return QStringLiteral("%1 - %2%3")
            .arg(track_num, 2, 10, QLatin1Char('0'))
            .arg(clean_title, ext);
    }
    return QStringLiteral("Track %1%2")
        .arg(track_num, 2, 10, QLatin1Char('0'))
        .arg(ext);
}

QByteArray build_tags_json(const QMap<QString, QString> &tags) {
    QJsonObject obj;
    for (auto it = tags.begin(); it != tags.end(); ++it) {
        const QString v = it.value().trimmed();
        if (!v.isEmpty()) {
            obj.insert(it.key(), v);
        }
    }
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

bool load_audio_disc_blocking(
    const QString &device,
    CancellationToken &cancel,
    const std::function<void(const QString &)> &progress,
    CdDiscToc &out_toc,
    QString &err_out
) {
    QString busy;
    if (!try_claim_optical_drive(device, QStringLiteral("load audio CD"), &busy)) {
        err_out = QStringLiteral("Optical drive %1 is busy (%2). Stop or finish that operation first.").arg(device, busy);
        return false;
    }
    auto release_guard = [&]() {
        release_optical_drive(device, QStringLiteral("load audio CD"));
    };

    const QByteArray dev_u8 = device.toUtf8();
    int32_t st = 0;
    char derr[512]{};
    if (zlaf_cd_drive_status(dev_u8.constData(), &st, derr, sizeof(derr)) != ZLAF_OK) {
        release_guard();
        err_out = derr[0] ? QString::fromUtf8(derr) : QStringLiteral("Cannot open optical drive %1.").arg(device);
        return false;
    }

    if (st != ZLAF_CD_STATUS_DISC_READY) {
        progress(QStringLiteral("Closing optical drive %1...").arg(device));
        derr[0] = '\0';
        const int tray_rc = zlaf_cd_tray_control(dev_u8.constData(), 0 /* close / load tray */, derr, sizeof(derr));
        if (tray_rc != ZLAF_OK) {
            release_guard();
            err_out = QStringLiteral(
                          "Could not close the tray on %1 (%2). Close the tray manually, insert an audio CD, then retry Load/Scan."
                      )
                          .arg(device, derr[0] ? QString::fromUtf8(derr) : QString::fromUtf8(zlaf_status_message(tray_rc)));
            return false;
        }
    }

    progress(QStringLiteral("Waiting for an audio CD in %1...").arg(device));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    QString last_toc_err;
    while (std::chrono::steady_clock::now() < deadline) {
        if (cancel.is_cancelled()) {
            release_guard();
            return false;
        }
        st = 0;
        if (zlaf_cd_drive_status(dev_u8.constData(), &st, derr, sizeof(derr)) == ZLAF_OK &&
            st == ZLAF_CD_STATUS_DISC_READY) {
            zlaf_cd_toc_t raw{};
            if (zlaf_cd_read_toc(dev_u8.constData(), &raw, derr, sizeof(derr)) == ZLAF_OK && raw.audio_track_count > 0) {
                out_toc = CdDiscToc{};
                out_toc.device = device;
                out_toc.audio_leadout_lba = raw.audio_leadout_lba;
                out_toc.raw_leadout_lba = raw.raw_leadout_lba;
                out_toc.musicbrainz_disc_id = QString::fromUtf8(raw.musicbrainz_disc_id);
                out_toc.cddb_disc_id = QString::fromUtf8(raw.cddb_disc_id);
                out_toc.ctdb_toc = QString::fromUtf8(raw.ctdb_toc);
                for (int i = 0; i < raw.track_count; ++i) {
                    if (raw.tracks[i].is_data) continue;
                    CdTrackEntry te;
                    te.track_number = raw.tracks[i].track_number;
                    te.start_lba = raw.tracks[i].start_lba;
                    te.sectors = raw.tracks[i].sectors;
                    te.duration_sec = raw.tracks[i].duration_sec;
                    out_toc.tracks.push_back(std::move(te));
                }
                release_guard();
                return true;
            }
            last_toc_err = QString::fromUtf8(derr);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(450));
    }
    release_guard();
    err_out = QStringLiteral("Timed out waiting for an audio CD in %1.%2")
                  .arg(device, last_toc_err.isEmpty() ? QStringLiteral(" No disc became ready.")
                                                      : QStringLiteral(" Last TOC error: ") + last_toc_err);
    return false;
}

} // namespace

QLineEdit *add_path_field(QFormLayout *layout, QWidget *label_widget, const std::function<void()> &on_browse, bool read_only) {
    auto *row = new QHBoxLayout();
    auto *entry = new QLineEdit();
    entry->setReadOnly(read_only);
    row->addWidget(entry, 1);
    auto *btn = new QPushButton(QStringLiteral("Browse..."));
    QObject::connect(btn, &QPushButton::clicked, entry, [on_browse]() {
        if (on_browse) on_browse();
    });
    row->addWidget(btn);
    layout->addRow(label_widget, row);
    return entry;
}

QLineEdit *add_path_field(QFormLayout *layout, const QString &label_text, const std::function<void()> &on_browse, bool read_only) {
    return add_path_field(layout, new QLabel(label_text), on_browse, read_only);
}

/* ================= PlaybackOutputSettingsWidget ================= */

PlaybackOutputSettingsWidget::PlaybackOutputSettingsWidget(
    MediaController *media,
    QSettings *settings,
    QCheckBox *exclusive_toggle,
    QWidget *parent
) : QWidget(parent), media_(media), settings_(settings), exclusive_(exclusive_toggle) {
#ifdef _WIN32
    settings_device_key_ = QStringLiteral("audio/windows_device");
#else
    settings_device_key_ = QStringLiteral("audio/linux_device");
#endif

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 4, 0, 4);
    layout->setSpacing(6);

    layout->addWidget(new QLabel(QStringLiteral("Audio output device")));
    devices_ = new QComboBox();
    devices_->setObjectName(QStringLiteral("audioOutputDevices"));
    devices_->addItem(QStringLiteral("System Default (Shared)"), QStringLiteral(""));
    const QString saved = settings_ ? settings_->value(settings_device_key_, QStringLiteral("")).toString() : QString();
    if (!saved.isEmpty()) {
        devices_->addItem(QStringLiteral("Saved output %1 (refresh to confirm)").arg(saved), saved);
        devices_->setCurrentIndex(1);
    }
    layout->addWidget(devices_);

    refresh_ = new QPushButton(QStringLiteral("Refresh audio devices"));
    connect(refresh_, &QPushButton::clicked, this, &PlaybackOutputSettingsWidget::refresh_devices);
    layout->addWidget(refresh_);

    media_->set_output_Routing(saved, devices_->currentText(), exclusive_ && exclusive_->isChecked());

    output_ = new QLabel(media_->last_output_status());
    output_->setTextFormat(Qt::PlainText);
    output_->setWordWrap(true);
    layout->addWidget(output_);

#ifdef _WIN32
    const QString notice_txt = QStringLiteral(
        "Shared output honors the selected endpoint and allows Windows mixer conversion to the endpoint's format. "
        "It is not bit-perfect. Bit-perfect requires an explicit exclusive WASAPI endpoint at the source format; "
        "volume, EQ and fades are bypassed. No fallback to a different device is used."
    );
#else
    const QString notice_txt = QStringLiteral(
        "System Default (Shared) uses desktop PipeWire/PulseAudio; other selections use the named audio endpoint. "
        "Shared output is not bit-perfect. Bit-perfect requires explicit direct ALSA hw access at the source rate; "
        "volume, EQ, fades and resampling are bypassed. No shared or different-device fallback is used."
    );
#endif
    auto *notice = new QLabel(notice_txt);
    notice->setWordWrap(true);
    layout->addWidget(notice);

    if (exclusive_) {
        connect(exclusive_, &QCheckBox::toggled, this, &PlaybackOutputSettingsWidget::apply);
    }
    connect(devices_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { apply(); });
    connect(media_, &MediaController::changed, this, [this]() {
        output_->setText(media_->last_output_status());
        update_controls();
    });
    update_controls();
}

void PlaybackOutputSettingsWidget::update_controls() {
    const bool busy = media_->has_job(QStringLiteral("DecodeTrack")) ||
                      media_->has_job(QStringLiteral("OutputDevices")) ||
                      media_->is_closing();
    if (exclusive_) setEnabledIfChanged(exclusive_, !busy);
    setEnabledIfChanged(devices_, !busy);
    setEnabledIfChanged(refresh_, !busy);
}

int PlaybackOutputSettingsWidget::set_device_inventory(const std::vector<AudioEndpointChoice> &devices) {
    inventory_ = devices;
    const QString previous = devices_->currentData().toString();
    QStringList labels;
    QVariantList keys;
    labels << QStringLiteral("System Default (Shared)");
    keys << QStringLiteral("");
    int count = 0;
    for (const auto &d : devices) {
        if (d.key.isEmpty()) continue;
        const QString lbl = d.host_api.isEmpty() ? d.name : QStringLiteral("%1 (%2)").arg(d.name, d.host_api);
        labels << lbl;
        keys << d.key;
        ++count;
    }
    if (!previous.isEmpty()) {
        bool found = false;
        for (const QVariant &k : keys) {
            if (k.toString() == previous) {
                found = true;
                break;
            }
        }
        if (!found) {
            labels << QStringLiteral("Unavailable: %1").arg(previous);
            keys << previous;
        }
    }
    if (!syncComboItemsIfChanged(devices_, labels, keys)) {
        return count;
    }
    int idx = devices_->findData(previous);
    if (idx >= 0) {
        QSignalBlocker blocker(devices_);
        devices_->setCurrentIndex(idx);
    }
    update_controls();
    media_->set_output_Routing(devices_->currentData().toString(), devices_->currentText(), exclusive_ && exclusive_->isChecked());
    return count;
}

void PlaybackOutputSettingsWidget::refresh_devices() {
    auto holder = std::make_shared<std::vector<AudioEndpointChoice>>();
    media_->run_job(
        QStringLiteral("OutputDevices"),
        [holder](CancellationToken &, const std::function<void(const QString &)> &, QString &) {
            *holder = enumerate_audio_endpoints();
        },
        [this, holder]() {
            const int cnt = set_device_inventory(*holder);
            emit media_->status(QStringLiteral("Found %1 output devices. Shared playback honors the selection; bit-perfect requires an exclusive hardware endpoint.").arg(cnt));
        }
    );
}

void PlaybackOutputSettingsWidget::apply() {
    const QString hw_id = devices_->currentData().toString();
    const bool excl = exclusive_ && exclusive_->isChecked();
    if (settings_) {
        settings_->setValue(QStringLiteral("audio/exclusive"), excl);
        settings_->setValue(settings_device_key_, hw_id);
        settings_->sync();
    }
    media_->set_output_Routing(hw_id, devices_->currentText(), excl);
    output_->setText(media_->last_output_status());
    update_controls();
}

void PlaybackOutputSettingsWidget::reset() {
    devices_->setCurrentIndex(0);
    apply();
}

void PlaybackOutputSettingsWidget::select_device_key(const QString &key) {
    const int idx = devices_->findData(key);
    if (idx >= 0) {
        devices_->setCurrentIndex(idx);
        apply();
    }
}

/* ================= ManualMetadataSearchWidget ================= */

ManualMetadataSearchWidget::ManualMetadataSearchWidget(
    MediaController *media,
    const QString &mode,
    const QString &prefix,
    std::function<void(const OnlineMetadataCandidate &, const QByteArray &)> on_apply,
    std::function<QString()> default_query_fn,
    std::function<const CdDiscToc *()> toc_fn,
    std::function<bool()> embed_art_fn,
    QWidget *parent
) : QWidget(parent),
    media_(media),
    mode_(mode),
    on_apply_(std::move(on_apply)),
    default_query_fn_(std::move(default_query_fn)),
    toc_fn_(std::move(toc_fn)),
    embed_art_fn_(std::move(embed_art_fn)) {

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 4, 0, 4);

    auto *info = new QLabel(QStringLiteral(
        "Manual online search queries metadata/artwork catalogues only (never uploads audio) "
        "and never applies the first hit automatically. Select a result to preview, then click Apply selected result."
    ));
    info->setWordWrap(true);
    layout->addWidget(info);

    auto *query_row = new QHBoxLayout();
    query_edit_ = new QLineEdit();
    query_edit_->setObjectName(prefix + QStringLiteral("ManualSearchQuery"));
    query_edit_->setPlaceholderText(QStringLiteral("Enter artist, album, or track title to search online..."));
    connect(query_edit_, &QLineEdit::returnPressed, this, &ManualMetadataSearchWidget::run_search);
    query_row->addWidget(query_edit_, 1);

    provider_combo_ = new QComboBox();
    provider_combo_->setObjectName(prefix + QStringLiteral("ManualSearchProvider"));
    if (mode_ == QStringLiteral("cd")) {
        provider_combo_->addItem(QStringLiteral("iTunes + CD TOC Sources"), QStringLiteral("cd_all"));
        provider_combo_->addItem(QStringLiteral("iTunes Albums"), QStringLiteral("itunes"));
        provider_combo_->addItem(QStringLiteral("MusicBrainz + Cover Art Archive"), QStringLiteral("musicbrainz"));
        provider_combo_->addItem(QStringLiteral("CD TOC Providers"), QStringLiteral("cd_toc"));
    } else {
        provider_combo_->addItem(QStringLiteral("iTunes"), QStringLiteral("itunes"));
        provider_combo_->addItem(QStringLiteral("MusicBrainz + Cover Art Archive"), QStringLiteral("musicbrainz"));
    }
    query_row->addWidget(provider_combo_);

    search_button_ = new QPushButton(QStringLiteral("Search online"));
    search_button_->setObjectName(prefix + QStringLiteral("ManualSearchButton"));
    connect(search_button_, &QPushButton::clicked, this, &ManualMetadataSearchWidget::run_search);
    query_row->addWidget(search_button_);
    layout->addLayout(query_row);

    results_list_ = new QListWidget();
    results_list_->setObjectName(prefix + QStringLiteral("ManualSearchResults"));
    results_list_->setMaximumHeight(130);
    connect(results_list_, &QListWidget::currentRowChanged, this, &ManualMetadataSearchWidget::on_selection_changed);
    layout->addWidget(results_list_);

    auto *preview_row = new QHBoxLayout();
    preview_art_ = new QLabel(QStringLiteral("No cover preview loaded."));
    preview_art_->setObjectName(prefix + QStringLiteral("ManualSearchPreviewArt"));
    preview_art_->setMinimumSize(96, 96);
    preview_art_->setMaximumSize(120, 120);
    preview_art_->setAlignment(Qt::AlignCenter);
    preview_art_->setWordWrap(true);
    preview_row->addWidget(preview_art_);

    preview_text_ = new QLabel(QStringLiteral("No result selected."));
    preview_text_->setObjectName(prefix + QStringLiteral("ManualSearchPreviewText"));
    preview_text_->setTextFormat(Qt::PlainText);
    preview_text_->setWordWrap(true);
    preview_row->addWidget(preview_text_, 1);
    layout->addLayout(preview_row);

    apply_button_ = new QPushButton(QStringLiteral("Apply selected result"));
    apply_button_->setObjectName(prefix + QStringLiteral("ManualSearchApply"));
    apply_button_->setEnabled(false);
    connect(apply_button_, &QPushButton::clicked, this, &ManualMetadataSearchWidget::apply_selected);
    layout->addWidget(apply_button_);

    connect(media_, &MediaController::changed, this, &ManualMetadataSearchWidget::update_buttons);
    update_buttons();
}

void ManualMetadataSearchWidget::seed_default_query_if_empty() {
    if (query_edit_->text().trimmed().isEmpty() && default_query_fn_) {
        const QString s = default_query_fn_().trimmed();
        if (!s.isEmpty()) query_edit_->setText(s);
    }
}

void ManualMetadataSearchWidget::clear_results(const QString &message) {
    ++preview_token_;
    candidates_.clear();
    current_preview_art_.clear();
    QSignalBlocker b(results_list_);
    results_list_->clear();
    results_list_->setCurrentRow(-1);
    preview_art_->clear();
    preview_art_->setText(QStringLiteral("No cover preview loaded."));
    preview_text_->setText(message);
    update_buttons();
}

void ManualMetadataSearchWidget::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    update_buttons();
}

void ManualMetadataSearchWidget::update_buttons() {
    if (!isVisible()) return;
    const bool busy = media_->has_job(QStringLiteral("Task")) ||
                      media_->has_job(QStringLiteral("ManualArtPreview"));
    setEnabledIfChanged(query_edit_, !busy);
    setEnabledIfChanged(provider_combo_, !busy);
    setEnabledIfChanged(search_button_, !busy);
    setEnabledIfChanged(results_list_, !busy);
    const int row = results_list_->currentRow();
    setEnabledIfChanged(apply_button_, !busy && row >= 0 && row < static_cast<int>(candidates_.size()));
}

QString ManualMetadataSearchWidget::format_candidate_row(const OnlineMetadataCandidate &c, const QString &mode) {
    QStringList parts;
    parts << QStringLiteral("[%1]").arg(c.source.isEmpty() ? QStringLiteral("Online") : c.source);
    if (!c.artist.isEmpty()) parts << c.artist;
    if (mode == QStringLiteral("single") && !c.title.isEmpty()) {
        parts << QStringLiteral("— %1").arg(c.title);
    }
    if (!c.album.isEmpty()) {
        parts << QStringLiteral("(%1%2)").arg(c.album, c.year.isEmpty() ? QString() : QStringLiteral(", ") + c.year);
    } else if (!c.year.isEmpty()) {
        parts << QStringLiteral("(%1)").arg(c.year);
    }
    return parts.join(QLatin1Char(' '));
}

void ManualMetadataSearchWidget::run_search() {
    const QString q = query_edit_->text().trimmed();
    const QString prov = provider_combo_->currentData().toString();
    const CdDiscToc *toc_ptr = toc_fn_ ? toc_fn_() : nullptr;
    if (prov != QStringLiteral("cd_toc") && q.isEmpty()) {
        emit media_->job_failed(QStringLiteral("Enter an artist, title, or album search query first."));
        return;
    }
    if (prov == QStringLiteral("cd_toc") && (!toc_ptr || toc_ptr->tracks.empty())) {
        emit media_->job_failed(QStringLiteral("Scan an audio CD before searching CD TOC providers."));
        return;
    }

    const std::optional<CdDiscToc> toc_copy = toc_ptr ? std::optional<CdDiscToc>(*toc_ptr) : std::nullopt;
    auto holder = std::make_shared<std::vector<OnlineMetadataCandidate>>();
    media_->run_job(
        QStringLiteral("Task"),
        [q, prov, mode = mode_, toc_copy, holder](CancellationToken &cancel, const std::function<void(const QString &)> &progress, QString &) {
            *holder = search_online_metadata(q, mode, prov, toc_copy ? &(*toc_copy) : nullptr, cancel, progress);
        },
        [this, holder]() {
            candidates_ = std::move(*holder);
            current_preview_art_.clear();
            {
                QSignalBlocker b(results_list_);
                results_list_->clear();
                for (const auto &c : candidates_) {
                    results_list_->addItem(format_candidate_row(c, mode_));
                }
                results_list_->setCurrentRow(-1);
            }
            preview_art_->clear();
            preview_art_->setText(QStringLiteral("Select a result to preview cover art."));
            if (!candidates_.empty()) {
                preview_text_->setText(QStringLiteral("Found %1 result(s). Select a result to preview metadata and cover art, then click Apply selected result.").arg(candidates_.size()));
                emit media_->status(QStringLiteral("Manual search returned %1 result(s). Select one and click Apply selected result.").arg(candidates_.size()));
            } else {
                preview_text_->setText(QStringLiteral("No matching online results were found."));
                emit media_->status(QStringLiteral("No matching online results were found."));
            }
            update_buttons();
        }
    );
}

void ManualMetadataSearchWidget::on_selection_changed(int row) {
    const int tok = ++preview_token_;
    current_preview_art_.clear();
    if (row < 0 || row >= static_cast<int>(candidates_.size())) {
        preview_text_->setText(QStringLiteral("No result selected."));
        preview_art_->clear();
        preview_art_->setText(QStringLiteral("No cover preview loaded."));
        update_buttons();
        return;
    }

    const OnlineMetadataCandidate &cand = candidates_[static_cast<size_t>(row)];
    preview_text_->setText(QStringLiteral("Source: %1\nArtist: %2\nAlbum: %3\nTitle: %4\nYear: %5")
                               .arg(cand.source,
                                    cand.artist.isEmpty() ? QStringLiteral("(none)") : cand.artist,
                                    cand.album.isEmpty() ? QStringLiteral("(none)") : cand.album,
                                    cand.title.isEmpty() ? QStringLiteral("(none)") : cand.title,
                                    cand.year.isEmpty() ? QStringLiteral("(none)") : cand.year));

    const bool want_art = !embed_art_fn_ || embed_art_fn_();
    if (!want_art || (cand.art_bytes.isEmpty() && cand.art_urls.isEmpty())) {
        preview_art_->clear();
        preview_art_->setText(want_art ? QStringLiteral("No artwork URL.") : QStringLiteral("Artwork disabled."));
        update_buttons();
        return;
    }

    if (!cand.art_bytes.isEmpty()) {
        current_preview_art_ = cand.art_bytes;
        QPixmap px;
        if (px.loadFromData(current_preview_art_)) {
            preview_art_->setText(QString());
            preview_art_->setPixmap(px.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
        update_buttons();
        return;
    }

    preview_art_->setText(QStringLiteral("Loading preview..."));
    const QStringList urls = cand.art_urls;
    auto art_holder = std::make_shared<QByteArray>();
    media_->run_job(
        QStringLiteral("ManualArtPreview"),
        [urls, art_holder](CancellationToken &cancel, const std::function<void(const QString &)> &, QString &) {
            *art_holder = download_first_available_artwork(urls, cancel);
        },
        [this, tok, row, art_holder]() {
            if (tok != preview_token_ || results_list_->currentRow() != row) return;
            current_preview_art_ = *art_holder;
            if (row >= 0 && row < static_cast<int>(candidates_.size())) {
                candidates_[static_cast<size_t>(row)].art_bytes = current_preview_art_;
            }
            QPixmap px;
            if (!current_preview_art_.isEmpty() && px.loadFromData(current_preview_art_)) {
                preview_art_->setText(QString());
                preview_art_->setPixmap(px.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            } else {
                preview_art_->setPixmap(QPixmap());
                preview_art_->setText(QStringLiteral("No cover preview."));
            }
            update_buttons();
        }
    );
}

void ManualMetadataSearchWidget::apply_selected() {
    const int row = results_list_->currentRow();
    if (row < 0 || row >= static_cast<int>(candidates_.size())) return;
    if (on_apply_) {
        on_apply_(candidates_[static_cast<size_t>(row)], current_preview_art_);
    }
}

/* ================= DiscPage (CD Ripper) ================= */

DiscPage::DiscPage(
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
    QWidget *parent
) : QWidget(parent),
    media_(media),
    settings_(settings),
    encoder_backend_combo_(encoder_backend_combo),
    save_log_(save_log),
    autoload_(autoload),
    use_c2_(use_c2),
    auto_eject_(auto_eject),
    auto_detect_(auto_detect),
    auto_metadata_(auto_metadata),
    embed_art_(embed_art),
    use_ctdb_(use_ctdb),
    add_files_to_queue_(std::move(add_files_to_queue)),
    play_cd_tracks_(std::move(play_cd_tracks)),
    sync_cd_queue_(std::move(sync_cd_queue)),
    remove_cd_queue_(std::move(remove_cd_queue)),
    on_disc_state_changed_(std::move(on_disc_state_changed)) {
    hydrator_ = new MetadataHydrator(this);

    auto *layout = new QVBoxLayout(this);
    auto *title = new QLabel(QStringLiteral("CD ripper"));
    title->setObjectName(QStringLiteral("title"));
    layout->addWidget(title);

    auto *notice = new QLabel(QStringLiteral(
        "Scan an audio CD to rip selected tracks to WAV or verified lossless .7ZLAF container (Settings > Conversion chooses V5/V6 encoder provenance; direct CD playback is available in Media Player). "
        "Secure mode (default) re-reads and verifies sectors; Fast / Burst mode reads in one pass with no redundant re-reads (unverified). "
        "C2 error-pointer reads use Windows SCSI pass-through or Linux SG_IO on compatible drives, and unrecoverable sector errors stop without concealment.\n"
        "Online disc lookup and CTDB verification/repair send disc TOC data to external providers when enabled in Settings. "
        "Both WAV and .7ZLAF rips apply resolved or manually edited track metadata, sanitized track filenames, and optional cover art."
    ));
    notice->setWordWrap(true);
    layout->addWidget(notice);

    drives_ = new QComboBox();
    layout->addWidget(drives_);

    auto *form = new QFormLayout();
    read_mode_ = new QComboBox();
    read_mode_->setObjectName(QStringLiteral("cdReadMode"));
    read_mode_->addItem(QStringLiteral("Secure (re-read & verify sectors)"), QStringLiteral("secure"));
    read_mode_->addItem(QStringLiteral("Fast / Burst (1-pass, no re-reads - not verified)"), QStringLiteral("fast"));
    if (settings_) {
        const QString saved_m = settings_->value(QStringLiteral("cd/read_mode"), QStringLiteral("secure")).toString();
        const int idx = read_mode_->findData(saved_m);
        if (idx >= 0) read_mode_->setCurrentIndex(idx);
    }
    form->addRow(QStringLiteral("CD read mode"), read_mode_);

    output_format_ = new QComboBox();
    output_format_->setObjectName(QStringLiteral("cdOutputFormat"));
    output_format_->addItem(QStringLiteral("WAV (uncompressed PCM)"), QStringLiteral("wav"));
    output_format_->addItem(QStringLiteral(".7ZLAF (verified lossless container)"), QStringLiteral("7zlaf"));
    if (settings_) {
        const QString saved_f = settings_->value(QStringLiteral("cd/output_format"), QStringLiteral("wav")).toString();
        const int idx = output_format_->findData(saved_f);
        if (idx >= 0) output_format_->setCurrentIndex(idx);
    }
    form->addRow(QStringLiteral("Output format"), output_format_);

    profile_label_ = new QLabel(QStringLiteral("Compression profile (.7ZLAF)"));
    profile_ = new QComboBox();
    profile_->setObjectName(QStringLiteral("cdCompressionProfile"));
    profile_->addItems({QStringLiteral("Fast"), QStringLiteral("Aggressive"), QStringLiteral("Insane")});
    if (settings_) {
        const QString saved_p = settings_->value(QStringLiteral("cd/compression_profile"), QStringLiteral("Fast")).toString();
        const int idx = profile_->findText(saved_p);
        if (idx >= 0) profile_->setCurrentIndex(idx);
    }
    form->addRow(profile_label_, profile_);

    output_label_ = new QLabel(QStringLiteral("Save WAV tracks to"));
    output_ = add_path_field(form, output_label_, [this]() {
        const QString f = QFileDialog::getExistingDirectory(this, QStringLiteral("Save ripped tracks"), default_output_folder(settings_));
        if (!f.isEmpty()) output_->setText(QDir::toNativeSeparators(f));
    });
    {
        const QString default_root =
            QDir(default_output_folder(settings_)).filePath(QStringLiteral("7ZLAF CD Rips"));
        const QString saved_root =
            settings_
                ? settings_->value(QStringLiteral("cd_ripper/output_root"), default_root).toString()
                : default_root;
        output_->setText(QDir::toNativeSeparators(saved_root));
        if (settings_) {
            connect(output_, &QLineEdit::editingFinished, this, [this]() {
                settings_->setValue(QStringLiteral("cd_ripper/output_root"), output_->text().trimmed());
            });
        }
    }

    read_offset_spin_ = new QSpinBox();
    read_offset_spin_->setObjectName(QStringLiteral("cdReadOffset"));
    read_offset_spin_->setRange(-4096, 4096);
    read_offset_spin_->setSuffix(QStringLiteral(" samples"));
    if (settings_) {
        read_offset_spin_->setValue(settings_->value(QStringLiteral("cd/read_offset_samples"), 0).toInt());
        connect(read_offset_spin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int val) {
            settings_->setValue(QStringLiteral("cd/read_offset_samples"), val);
        });
        connect(read_mode_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            settings_->setValue(QStringLiteral("cd/read_mode"), selected_read_mode());
        });
        connect(output_format_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            settings_->setValue(QStringLiteral("cd/output_format"), selected_output_format());
        });
        connect(profile_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            settings_->setValue(QStringLiteral("cd/compression_profile"), profile_->currentText());
        });
    }
    form->addRow(QStringLiteral("Drive read offset"), read_offset_spin_);
    layout->addLayout(form);

    format_notice_ = new QLabel();
    format_notice_->setObjectName(QStringLiteral("cdFormatNotice"));
    format_notice_->setWordWrap(true);
    layout->addWidget(format_notice_);

    auto *grid = new QGridLayout();
    struct BtnSpec { QString text; QString obj; std::function<void()> cb; bool is_rip; };
    const std::vector<BtnSpec> specs = {
        {QStringLiteral("Refresh drives"), QString(), [this]() { refresh_drives(); }, false},
        {QStringLiteral("Load / scan audio CD"), QStringLiteral("loadRipperCd"), [this]() { scan(); }, false},
        {QStringLiteral("Look up disc online"), QString(), [this]() { lookup_metadata(); }, false},
        {QStringLiteral("Eject"), QStringLiteral("ejectRipperCd"), [this]() { eject(); }, false},
        {QStringLiteral("Rip selected tracks to WAV"), QStringLiteral("ripSelectedCdTracks"), [this]() { rip(); }, true}
    };
    for (size_t i = 0; i < specs.size(); ++i) {
        auto *b = new QPushButton(specs[i].text);
        if (!specs[i].obj.isEmpty()) b->setObjectName(specs[i].obj);
        if (specs[i].is_rip) rip_button_ = b;
        connect(b, &QPushButton::clicked, this, specs[i].cb);
        grid->addWidget(b, static_cast<int>(i / 3), static_cast<int>(i % 3));
        buttons_.push_back(b);
    }
    manual_search_toggle_ = new QPushButton(QStringLiteral("Manual online search..."));
    manual_search_toggle_->setObjectName(QStringLiteral("toggleCdManualSearch"));
    manual_search_toggle_->setCheckable(true);
    grid->addWidget(manual_search_toggle_, 1, 2);
    layout->addLayout(grid);

    manual_search_ = new ManualMetadataSearchWidget(
        media_,
        QStringLiteral("cd"),
        QStringLiteral("cd"),
        [this](const OnlineMetadataCandidate &c, const QByteArray &art) { apply_manual_metadata(c, art); },
        [this]() {
            QStringList p;
            if (!artist_entry_->text().trimmed().isEmpty()) p << artist_entry_->text().trimmed();
            if (!album_entry_->text().trimmed().isEmpty()) p << album_entry_->text().trimmed();
            return p.join(QLatin1Char(' '));
        },
        [this]() -> const CdDiscToc * { return toc_ ? &(*toc_) : nullptr; },
        [this]() { return !embed_art_ || embed_art_->isChecked(); }
    );
    manual_search_->setVisible(false);
    layout->addWidget(manual_search_);
    connect(manual_search_toggle_, &QPushButton::toggled, this, [this](bool checked) {
        manual_search_->setVisible(checked);
        if (checked) manual_search_->seed_default_query_if_empty();
    });

    connect(read_mode_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { update_format_ui(); });
    connect(output_format_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { update_format_ui(); });
    connect(profile_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { update_format_ui(); });
    if (encoder_backend_combo_) {
        connect(encoder_backend_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { update_format_ui(); });
    }

    auto *meta_bar = new QHBoxLayout();
    artist_entry_ = new QLineEdit();
    artist_entry_->setObjectName(QStringLiteral("cdArtistEdit"));
    artist_entry_->setPlaceholderText(QStringLiteral("Artist (editable)"));
    album_entry_ = new QLineEdit();
    album_entry_->setObjectName(QStringLiteral("cdAlbumEdit"));
    album_entry_->setPlaceholderText(QStringLiteral("Album (editable)"));
    year_entry_ = new QLineEdit();
    year_entry_->setObjectName(QStringLiteral("cdYearEdit"));
    year_entry_->setPlaceholderText(QStringLiteral("Year"));
    year_entry_->setMaximumWidth(96);
    meta_bar->addWidget(new QLabel(QStringLiteral("Artist")));
    meta_bar->addWidget(artist_entry_, 2);
    meta_bar->addWidget(new QLabel(QStringLiteral("Album")));
    meta_bar->addWidget(album_entry_, 2);
    meta_bar->addWidget(new QLabel(QStringLiteral("Year")));
    meta_bar->addWidget(year_entry_);
    layout->addLayout(meta_bar);

    disc_metadata_ = new QLabel(QStringLiteral("No online disc metadata loaded."));
    disc_metadata_->setTextFormat(Qt::PlainText);
    disc_metadata_->setWordWrap(true);
    layout->addWidget(disc_metadata_);

    table_ = new QTableWidget(0, 4);
    table_->setMinimumHeight(88);
    table_->setHorizontalHeaderLabels({QStringLiteral("Rip"), QStringLiteral("Track"), QStringLiteral("Duration"), QStringLiteral("Track title")});
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->verticalHeader()->setVisible(false);
    table_->setAlternatingRowColors(true);
    table_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
    layout->addWidget(table_, 1);

    connect(artist_entry_, &QLineEdit::textEdited, this, [this](const QString &v) {
        artist_user_dirty_ = true;
        if (hydrator_) {
            MetadataHydrator::upgrade_field(hydrated_.artist, v, MetaProvenance::UserEdited);
            hydrator_->mark_user_edited(hydrated_, false, true, false, false, false);
        }
    });
    connect(album_entry_, &QLineEdit::textEdited, this, [this](const QString &v) {
        album_user_dirty_ = true;
        if (hydrator_) {
            MetadataHydrator::upgrade_field(hydrated_.album, v, MetaProvenance::UserEdited);
            hydrator_->mark_user_edited(hydrated_, false, false, true, false, false);
        }
    });
    connect(year_entry_, &QLineEdit::textEdited, this, [this](const QString &v) {
        year_user_dirty_ = true;
        if (hydrator_) {
            MetadataHydrator::upgrade_field(hydrated_.year, v, MetaProvenance::UserEdited);
            hydrator_->mark_user_edited(hydrated_, false, false, false, true, false);
        }
    });
    connect(artist_entry_, &QLineEdit::textChanged, this, [this](const QString &) {
        if (!updating_metadata_ui_ && toc_) apply_inline_manual_edits();
    });
    connect(album_entry_, &QLineEdit::textChanged, this, [this](const QString &) {
        if (!updating_metadata_ui_ && toc_) apply_inline_manual_edits();
    });
    connect(year_entry_, &QLineEdit::textChanged, this, [this](const QString &) {
        if (!updating_metadata_ui_ && toc_) apply_inline_manual_edits();
    });
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {
        if (!updating_metadata_ui_ && toc_ && it && it->column() == 3) {
            const int r = it->row();
            if (r >= 0) {
                if (static_cast<size_t>(r) >= track_title_user_dirty_.size()) {
                    track_title_user_dirty_.resize(std::max<size_t>(toc_->tracks.size(), static_cast<size_t>(r + 1)), false);
                }
                track_title_user_dirty_[static_cast<size_t>(r)] = true;
            }
            apply_inline_manual_edits();
        }
    });

    cancel_button_ = new QPushButton(QStringLiteral("Cancel operation"));
    cancel_button_->setObjectName(QStringLiteral("cancelDiscOperation"));
    cancel_button_->setEnabled(false);
    connect(cancel_button_, &QPushButton::clicked, media_, &MediaController::cancel_jobs);
    layout->addWidget(cancel_button_);

    connect(media_, &MediaController::changed, this, &DiscPage::update_buttons);
    connect(drives_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        detected_signature_.clear();
        monitor_error_.clear();
        clear_disc();
    });

    monitor_timer_ = new QTimer(this);
    monitor_timer_->setInterval(5000);
    connect(monitor_timer_, &QTimer::timeout, this, &DiscPage::poll_disc);
    monitor_timer_->start();

    if (auto_detect_) {
        connect(auto_detect_, &QCheckBox::toggled, this, [this](bool enabled) {
            if (enabled) {
                if (toc_) sync_queue_for_current_disc(false);
                else { detected_signature_.clear(); poll_disc(); }
            }
        });
    }
    if (auto_metadata_) {
        connect(auto_metadata_, &QCheckBox::toggled, this, [this](bool enabled) {
            if (!enabled) {
                media_->cancel_job(QStringLiteral("AutoCdLookup"));
                return;
            }
            if (toc_ && !disc_meta_result_ && metadata_source_ != QStringLiteral("manual")) {
                start_auto_lookup_for_toc(*toc_, metadata_generation_);
            }
        });
    }

    update_format_ui();
}

QString DiscPage::selected_read_mode() const { return read_mode_->currentData().toString(); }
QString DiscPage::selected_output_format() const { return output_format_->currentData().toString(); }
QString DiscPage::selected_encoder_backend() const {
    if (encoder_backend_combo_) return normalize_encoder_backend_id(encoder_backend_combo_->currentData().toString());
    if (settings_) return normalize_encoder_backend_id(settings_->value(QStringLiteral("conversion/encoder_backend")).toString());
    return QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD);
}

bool DiscPage::profile_should_be_enabled(bool busy) const {
    if (busy || selected_output_format() != QStringLiteral("7zlaf")) return false;
    return get_encoder_backend_spec(selected_encoder_backend()).supports_profile_selection;
}

void DiscPage::update_format_ui() {
    const bool is_7z = selected_output_format() == QStringLiteral("7zlaf");
    const bool is_fast = selected_read_mode() == QStringLiteral("fast");
    const bool busy = media_->has_job(QStringLiteral("Task")) || media_->has_job(QStringLiteral("DiscMonitor"));
    const bool prof_en = profile_should_be_enabled(busy);
    profile_->setEnabled(prof_en);
    profile_label_->setEnabled(prof_en);
    profile_->setToolTip((is_7z && !prof_en && !busy)
                             ? QStringLiteral("Compression profile selection applies only to Standard v5 (multi-core).")
                             : QString());
    output_label_->setText(is_7z ? QStringLiteral("Save .7ZLAF tracks to") : QStringLiteral("Save WAV tracks to"));
    if (rip_button_) {
        rip_button_->setText(is_7z ? QStringLiteral("Rip selected tracks to .7ZLAF") : QStringLiteral("Rip selected tracks to WAV"));
    }
    const QString read_clause = is_fast
                                    ? QStringLiteral(" Read mode: Fast / Burst performs a single pass with no redundant sector re-reads (CD read is not verified unless CTDB matches); short or failed reads still abort without concealment.")
                                    : QString();
    if (is_7z) {
        const auto spec = get_encoder_backend_spec(selected_encoder_backend());
        const QString eff = resolve_effective_encoder_profile(spec.id, profile_->currentText());
        const QString gen = encoder_generation_ui_label(spec.id);
        const QString container = encoder_container_ui_label(spec.id);
        format_notice_->setText(QStringLiteral(
            "Output: verified lossless %1 with %2 encoder provenance (%3 profile, %4 backend from Settings > Conversion). "
            "Exact PCM SHA-256, resolved track metadata, and optional artwork are verified against the staged WAV before publishing; existing files are never overwritten.%5"
        ).arg(container, gen, eff, spec.short_label, read_clause));
    } else {
        format_notice_->setText(QStringLiteral(
            "Output: uncompressed 16-bit/44.1 kHz WAV with resolved ID3v2 track metadata and optional artwork. Existing files are never overwritten.%1"
        ).arg(read_clause));
    }
}

void DiscPage::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    update_buttons();
}

void DiscPage::update_buttons() {
    if (!isVisible()) return;
    const bool busy = media_->has_job(QStringLiteral("Task")) || media_->has_job(QStringLiteral("DiscMonitor"));
    for (auto *b : buttons_) setEnabledIfChanged(b, !busy);
    setEnabledIfChanged(drives_, !busy);
    setEnabledIfChanged(read_mode_, !busy);
    setEnabledIfChanged(output_format_, !busy);
    setEnabledIfChanged(read_offset_spin_, !busy);
    const bool prof_en = profile_should_be_enabled(busy);
    setEnabledIfChanged(profile_, prof_en);
    setEnabledIfChanged(profile_label_, prof_en);
    setEnabledIfChanged(artist_entry_, !busy);
    setEnabledIfChanged(album_entry_, !busy);
    setEnabledIfChanged(year_entry_, !busy);
    setEnabledIfChanged(manual_search_toggle_, !busy);
    setEnabledIfChanged(cancel_button_, busy || media_->has_job(QStringLiteral("ManualArtPreview")));
    manual_search_->update_buttons();
    if (on_disc_state_changed_) on_disc_state_changed_();
}

void DiscPage::select_drive(const QString &device) {
    const QString t = device.trimmed();
    if (t.isEmpty() || drives_->currentText() == t) return;
    const int idx = drives_->findText(t);
    if (idx >= 0) drives_->setCurrentIndex(idx);
}

void DiscPage::clear_disc(const QString &device) {
    const QString target = !device.isEmpty() ? device : (toc_ ? toc_->device : QString());
    ++disc_epoch_;
    ++metadata_generation_;
    if (hydrator_) {
        const uint64_t gen = hydrator_->begin_session();
        hydrated_ = HydratedTrackMeta{};
        hydrated_.generation_id = gen;
    }
    metadata_source_ = QStringLiteral("none");
    toc_.reset();
    disc_meta_result_.reset();
    disc_artwork_.clear();
    last_toc_signature_.clear();
    artist_user_dirty_ = false;
    album_user_dirty_ = false;
    year_user_dirty_ = false;
    track_title_user_dirty_.clear();

    updating_metadata_ui_ = true;
    artist_entry_->clear();
    album_entry_->clear();
    year_entry_->clear();
    table_->setRowCount(0);
    updating_metadata_ui_ = false;

    disc_metadata_->setText(QStringLiteral("No online disc metadata loaded."));
    manual_search_->clear_results(QStringLiteral("No disc loaded; scan an audio CD before searching."));
    if (!target.isEmpty() && remove_cd_queue_) {
        remove_cd_queue_(target);
    }
    if (on_disc_state_changed_) on_disc_state_changed_();
}

void DiscPage::sync_queue_for_current_disc(bool only_if_present) {
    if (!toc_ || !sync_cd_queue_) return;
    sync_cd_queue_(*toc_, disc_meta_result_ ? &(*disc_meta_result_) : nullptr, disc_artwork_, only_if_present);
}

void DiscPage::apply_inline_manual_edits() {
    if (!toc_) return;
    ++metadata_generation_;
    metadata_source_ = QStringLiteral("manual");
    detected_signature_ = toc_->signature();

    OnlineMetadataCandidate edited;
    edited.source = disc_meta_result_ && !disc_meta_result_->source.isEmpty()
                        ? disc_meta_result_->source
                        : QStringLiteral("Manual edit");
    edited.artist = artist_entry_->text().trimmed();
    edited.album = album_entry_->text().trimmed();
    edited.year = year_entry_->text().trimmed();
    edited.art_bytes = disc_artwork_;

    bool any_title = false;
    for (size_t row = 0; row < toc_->tracks.size(); ++row) {
        CdTrackEntry tr = toc_->tracks[row];
        if (auto *cell = table_->item(static_cast<int>(row), 3)) {
            tr.title = cell->text().trimmed();
            if (!tr.title.isEmpty()) any_title = true;
        }
        edited.tracks.push_back(std::move(tr));
    }

    disc_meta_result_ = edited;
    QStringList fields;
    if (!edited.artist.isEmpty()) fields << edited.artist;
    if (!edited.album.isEmpty()) fields << edited.album;
    if (!edited.year.isEmpty()) fields << edited.year;
    if (!fields.isEmpty() || any_title) {
        disc_metadata_->setText(!fields.isEmpty() ? fields.join(QStringLiteral(" - ")) : QStringLiteral("Manual track metadata edited"));
    } else {
        disc_metadata_->setText(QStringLiteral("Manual metadata cleared."));
    }
    sync_queue_for_current_disc(true);
    if (on_disc_state_changed_) on_disc_state_changed_();
}

void DiscPage::apply_manual_metadata(const OnlineMetadataCandidate &cand, const QByteArray &artwork) {
    if (!toc_) {
        emit media_->job_failed(QStringLiteral("Scan an audio CD before applying manual disc metadata."));
        return;
    }
    ++metadata_generation_;
    metadata_source_ = QStringLiteral("manual");
    detected_signature_ = toc_->signature();

    OnlineMetadataCandidate applied = cand;
    applied.art_bytes = artwork;
    if (applied.tracks.size() != toc_->tracks.size()) {
        applied.tracks.clear();
    }
    disc_meta_result_ = applied;
    disc_artwork_ = artwork;

    if (hydrator_) {
        const uint64_t gen = hydrator_->begin_session();
        hydrated_ = HydratedTrackMeta{};
        hydrated_.generation_id = gen;
        hydrator_->merge_online(hydrated_, applied, artwork, gen);
        hydrator_->mark_user_edited(
            hydrated_,
            !applied.tracks.empty(),
            !applied.artist.isEmpty(),
            !applied.album.isEmpty(),
            !applied.year.isEmpty(),
            !artwork.isEmpty()
        );
        applied.artist = hydrated_.artist.value;
        applied.album = hydrated_.album.value;
        applied.year = hydrated_.year.value;
        if (!hydrated_.art.bytes.isEmpty()) {
            disc_artwork_ = hydrated_.art.bytes;
            applied.art_bytes = disc_artwork_;
        }
        disc_meta_result_ = applied;
    }

    QStringList fields;
    if (!applied.artist.isEmpty()) fields << applied.artist;
    if (!applied.album.isEmpty()) fields << applied.album;
    if (!applied.year.isEmpty()) fields << applied.year;
    disc_metadata_->setText(!fields.isEmpty() ? fields.join(QStringLiteral(" - ")) : QStringLiteral("Manual metadata applied"));

    updating_metadata_ui_ = true;
    artist_entry_->setText(applied.artist);
    album_entry_->setText(applied.album);
    year_entry_->setText(applied.year);
    artist_user_dirty_ = !applied.artist.isEmpty();
    album_user_dirty_ = !applied.album.isEmpty();
    year_user_dirty_ = !applied.year.isEmpty();
    track_title_user_dirty_.assign(static_cast<size_t>(table_->rowCount()), !applied.tracks.empty());
    for (int row = 0; row < table_->rowCount(); ++row) {
        const QString t = (static_cast<size_t>(row) < applied.tracks.size()) ? applied.tracks[static_cast<size_t>(row)].title : QString();
        auto *it = new QTableWidgetItem(t);
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
        table_->setItem(row, 3, it);
    }
    updating_metadata_ui_ = false;

    sync_queue_for_current_disc(true);
    if (on_disc_state_changed_) on_disc_state_changed_();
    emit media_->status(QStringLiteral("Applied manual disc metadata from %1.").arg(applied.source));
}

void DiscPage::refresh_drives() {
    auto holder = std::make_shared<QStringList>();
    media_->run_job(
        QStringLiteral("Task"),
        [holder](CancellationToken &, const std::function<void(const QString &)> &, QString &) {
            char drives[32][64]{};
            size_t cnt = 0;
            if (zlaf_cd_list_drives(drives, 32, &cnt) == ZLAF_OK) {
                for (size_t i = 0; i < cnt; ++i) {
                    holder->push_back(QString::fromUtf8(drives[i]));
                }
            }
        },
        [this, holder]() {
            if (combo_item_texts(drives_) == *holder) {
                emit media_->status(QStringLiteral("Found %1 optical drives.").arg(holder->size()));
                return;
            }
            if (!syncComboItemsIfChanged(drives_, *holder)) return;
            detected_signature_.clear();
            last_toc_signature_.clear();
            clear_disc();
            emit media_->status(QStringLiteral("Found %1 optical drives.").arg(holder->size()));
        }
    );
}

void DiscPage::disc_loaded(const CdDiscToc &toc, bool auto_queue) {
    ++metadata_generation_;
    metadata_source_ = QStringLiteral("none");
    toc_ = toc;
    last_toc_signature_ = toc.signature();
    disc_artwork_.clear();
    disc_meta_result_.reset();
    if (hydrator_) {
        const uint64_t gen = hydrator_->begin_session();
        hydrated_ = HydratedTrackMeta{};
        hydrated_.generation_id = gen;
    }
    manual_search_->clear_results(QStringLiteral("New disc scanned; run Search online to choose a release."));
    artist_user_dirty_ = false;
    album_user_dirty_ = false;
    year_user_dirty_ = false;
    track_title_user_dirty_.assign(toc.tracks.size(), false);

    updating_metadata_ui_ = true;
    artist_entry_->clear();
    album_entry_->clear();
    year_entry_->clear();
    table_->setRowCount(static_cast<int>(toc.tracks.size()));
    for (size_t row = 0; row < toc.tracks.size(); ++row) {
        const auto &tr = toc.tracks[row];
        auto *chk = new QTableWidgetItem();
        chk->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        chk->setCheckState(Qt::Checked);
        table_->setItem(static_cast<int>(row), 0, chk);

        auto *num_it = new QTableWidgetItem(QString::number(tr.track_number));
        num_it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        table_->setItem(static_cast<int>(row), 1, num_it);

        const int secs = static_cast<int>(tr.duration_sec);
        auto *dur_it = new QTableWidgetItem(QStringLiteral("%1:%2").arg(secs / 60).arg(secs % 60, 2, 10, QLatin1Char('0')));
        dur_it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        table_->setItem(static_cast<int>(row), 2, dur_it);

        auto *ttl_it = new QTableWidgetItem(QString());
        ttl_it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
        table_->setItem(static_cast<int>(row), 3, ttl_it);
    }
    updating_metadata_ui_ = false;

    disc_metadata_->setText(QStringLiteral("No online disc metadata loaded."));
    if (auto_queue) {
        sync_queue_for_current_disc(false);
    }
    if (on_disc_state_changed_) on_disc_state_changed_();
    emit media_->status(QStringLiteral("Scanned %1 audio tracks.").arg(toc.tracks.size()));
}

void DiscPage::scan() {
    const QString dev = drives_->currentText().trimmed();
    if (dev.isEmpty()) {
        emit media_->job_failed(QStringLiteral("Refresh and select an optical drive first."));
        return;
    }
    if (media_->uses_cd_device(dev)) {
        emit media_->job_failed(QStringLiteral("Stop direct CD playback on %1 before rescanning the disc.").arg(dev));
        return;
    }
    media_->cancel_job(QStringLiteral("AutoCdLookup"));
    media_->cancel_job(QStringLiteral("DiscMonitor"));
    clear_disc(dev);
    const int expected_epoch = disc_epoch_;
    auto toc_holder = std::make_shared<CdDiscToc>();

    media_->run_job(
        QStringLiteral("Task"),
        [dev, toc_holder](CancellationToken &cancel, const std::function<void(const QString &)> &progress, QString &err_out) {
            load_audio_disc_blocking(dev, cancel, progress, *toc_holder, err_out);
        },
        [this, expected_epoch, dev, toc_holder]() {
            if (disc_epoch_ != expected_epoch || drives_->currentText().trimmed() != dev) return;
            detected_signature_ = toc_holder->signature();
            const bool auto_q = auto_detect_ && auto_detect_->isChecked();
            disc_loaded(*toc_holder, auto_q);
            if (!auto_metadata_ || auto_metadata_->isChecked()) {
                start_auto_lookup_for_toc(*toc_holder, metadata_generation_);
            }
        }
    );
}

void DiscPage::load_or_play_from_player(bool play_immediately) {
    const QString dev = drives_->currentText().trimmed();
    if (dev.isEmpty()) {
        emit media_->job_failed(QStringLiteral("Refresh and select an optical drive first."));
        return;
    }
    if (toc_ && normalize_optical_device_id(toc_->device) == normalize_optical_device_id(dev)) {
        if (play_immediately) {
            if (play_cd_tracks_) {
                play_cd_tracks_(*toc_, disc_meta_result_ ? &(*disc_meta_result_) : nullptr, disc_artwork_);
            }
        } else {
            sync_queue_for_current_disc(false);
            emit media_->status(QStringLiteral("Loaded %1 CD tracks from %2 into player queue.").arg(toc_->tracks.size()).arg(dev));
        }
        if (on_disc_state_changed_) on_disc_state_changed_();
        return;
    }

    if (play_immediately && media_->uses_cd_device(dev)) {
        media_->release_cd_device(dev);
    }
    media_->cancel_job(QStringLiteral("AutoCdLookup"));
    media_->cancel_job(QStringLiteral("DiscMonitor"));
    const int expected_epoch = ++disc_epoch_;
    auto toc_holder = std::make_shared<CdDiscToc>();

    media_->run_job(
        QStringLiteral("Task"),
        [dev, toc_holder](CancellationToken &cancel, const std::function<void(const QString &)> &progress, QString &err_out) {
            load_audio_disc_blocking(dev, cancel, progress, *toc_holder, err_out);
        },
        [this, expected_epoch, dev, play_immediately, toc_holder]() {
            if (disc_epoch_ != expected_epoch || drives_->currentText().trimmed() != dev) return;
            detected_signature_ = toc_holder->signature();
            clear_disc(dev);
            disc_loaded(*toc_holder, !play_immediately);
            if (play_immediately && play_cd_tracks_) {
                play_cd_tracks_(*toc_holder, nullptr, {});
            }
            if (!auto_metadata_ || auto_metadata_->isChecked()) {
                start_auto_lookup_for_toc(*toc_holder, metadata_generation_);
            }
        }
    );
}

void DiscPage::start_auto_lookup_for_toc(const CdDiscToc &toc, int expected_gen) {
    if (media_->has_job(QStringLiteral("AutoCdLookup")) || media_->is_closing()) return;
    const QString expected_sig = toc.signature();
    const int expected_epoch = disc_epoch_;
    auto holder = std::make_shared<OnlineMetadataCandidate>();

    media_->run_job(
        QStringLiteral("AutoCdLookup"),
        [toc, holder](CancellationToken &cancel, const std::function<void(const QString &)> &progress, QString &) {
            *holder = lookup_cd_disc_online(toc, cancel, progress);
        },
        [this, expected_epoch, expected_sig, expected_gen, holder]() {
            if (disc_epoch_ != expected_epoch || !toc_ || toc_->signature() != expected_sig) return;
            if (auto_metadata_ && !auto_metadata_->isChecked()) return;
            if (metadata_source_ == QStringLiteral("manual") || metadata_generation_ != expected_gen) return;
            if (holder->album.isEmpty() && holder->artist.isEmpty()) return;
            display_metadata(*toc_, *holder, QStringLiteral("auto"));
        }
    );
}

void DiscPage::lookup_metadata() {
    if (!toc_) {
        emit media_->job_failed(QStringLiteral("Scan an audio CD before looking up its metadata."));
        return;
    }
    const CdDiscToc snap = *toc_;
    const int expected_epoch = disc_epoch_;
    auto holder = std::make_shared<OnlineMetadataCandidate>();

    media_->run_job(
        QStringLiteral("Task"),
        [snap, holder](CancellationToken &cancel, const std::function<void(const QString &)> &progress, QString &err_out) {
            *holder = lookup_cd_disc_online(snap, cancel, progress);
            if (!cancel.is_cancelled() && holder->album.isEmpty() && holder->artist.isEmpty()) {
                err_out = QStringLiteral("No CD metadata was returned by the online providers.");
            }
        },
        [this, expected_epoch, snap, holder]() {
            if (disc_epoch_ != expected_epoch || !toc_ || toc_->signature() != snap.signature()) return;
            display_metadata(*toc_, *holder, QStringLiteral("lookup"));
        }
    );
}

void DiscPage::display_metadata(const CdDiscToc &toc, const OnlineMetadataCandidate &res, const QString &source_kind) {
    if (!toc_ || toc_->signature() != toc.signature()) return;
    if (source_kind == QStringLiteral("auto") && metadata_source_ == QStringLiteral("manual")) return;

    OnlineMetadataCandidate applied = res;
    if (hydrator_) {
        const uint64_t gen = hydrator_->current_generation();
        if (hydrated_.generation_id != gen) {
            hydrated_ = HydratedTrackMeta{};
            hydrated_.generation_id = gen;
        }
        if (!hydrator_->merge_online(hydrated_, res, res.art_bytes, gen) &&
            hydrated_.artist.value.isEmpty() && hydrated_.album.value.isEmpty() && hydrated_.year.value.isEmpty()) {
            /* Still allow UI refresh when ranks blocked upgrades but fields already match. */
        }
        applied.artist = hydrated_.artist.value;
        applied.album = hydrated_.album.value;
        applied.year = hydrated_.year.value;
        if (!hydrated_.art.bytes.isEmpty()) {
            applied.art_bytes = hydrated_.art.bytes;
        }
    }

    QStringList fields;
    if (!applied.artist.isEmpty()) fields << applied.artist;
    if (!applied.album.isEmpty()) fields << applied.album;
    if (!applied.year.isEmpty()) fields << applied.year;
    setLabelTextIfChanged(disc_metadata_,
                          !fields.isEmpty() ? fields.join(QStringLiteral(" - "))
                                            : QStringLiteral("No album information returned"));

    if (!res.tracks.empty() && res.tracks.size() != toc.tracks.size()) {
        emit media_->status(QStringLiteral("Metadata from %1: track count differs; titles and artwork were not applied.").arg(res.source));
        return;
    }

    disc_artwork_ = applied.art_bytes;
    disc_meta_result_ = applied;
    metadata_source_ = source_kind;

    updating_metadata_ui_ = true;
    setTextIfCleanAndUnfocused(artist_entry_, applied.artist, &artist_user_dirty_);
    setTextIfCleanAndUnfocused(album_entry_, applied.album, &album_user_dirty_);
    setTextIfCleanAndUnfocused(year_entry_, applied.year, &year_user_dirty_);
    if (!table_is_editing(table_)) {
        for (size_t row = 0; row < toc.tracks.size(); ++row) {
            const bool row_dirty = row < track_title_user_dirty_.size() && track_title_user_dirty_[row];
            if (row_dirty) {
                if (auto *existing = table_->item(static_cast<int>(row), 3)) {
                    if (disc_meta_result_ && row < disc_meta_result_->tracks.size()) {
                        disc_meta_result_->tracks[row].title = existing->text().trimmed();
                    }
                }
                continue;
            }
            const QString ttl = (row < res.tracks.size()) ? res.tracks[row].title : QString();
            auto *it = new QTableWidgetItem(ttl);
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
            table_->setItem(static_cast<int>(row), 3, it);
        }
    }
    updating_metadata_ui_ = false;

    const bool auto_load = auto_detect_ && auto_detect_->isChecked();
    sync_queue_for_current_disc(!(source_kind == QStringLiteral("auto") && auto_load));
    if (on_disc_state_changed_) on_disc_state_changed_();
    emit media_->status(QStringLiteral("Metadata loaded from %1.").arg(res.source));
}

void DiscPage::poll_disc() {
    if (media_->is_closing() || media_->has_any_jobs()) return;
    const QString dev = drives_->currentText().trimmed();
    if (!dev.isEmpty() && (!optical_drive_owner(dev).isEmpty() || media_->uses_cd_device(dev))) {
        return;
    }

    const int expected_epoch = disc_epoch_;
    const QString prev_sig = detected_signature_;

    struct PollOutcome {
        QString state;
        QStringList drives;
        CdDiscToc toc;
        QString error;
    };
    auto out = std::make_shared<PollOutcome>();

    media_->run_job(
        QStringLiteral("DiscMonitor"),
        [dev, prev_sig, out](CancellationToken &, const std::function<void(const QString &)> &, QString &) {
            if (dev.isEmpty()) {
                char drives[32][64]{};
                size_t cnt = 0;
                if (zlaf_cd_list_drives(drives, 32, &cnt) == ZLAF_OK) {
                    for (size_t i = 0; i < cnt; ++i) out->drives << QString::fromUtf8(drives[i]);
                }
                out->state = QStringLiteral("drives");
                return;
            }
            if (!optical_drive_owner(dev).isEmpty()) {
                out->state = QStringLiteral("busy");
                return;
            }
            const QByteArray u8 = dev.toUtf8();
            int32_t st = 0;
            char err[512]{};
            if (zlaf_cd_drive_status(u8.constData(), &st, err, sizeof(err)) != ZLAF_OK) {
                out->state = QStringLiteral("error");
                out->error = QString::fromUtf8(err);
                return;
            }
            if (st != ZLAF_CD_STATUS_DISC_READY) {
                out->state = (st == ZLAF_CD_STATUS_NO_MEDIA) ? QStringLiteral("empty") : QStringLiteral("pending");
                return;
            }
            zlaf_cd_toc_t raw{};
            if (zlaf_cd_read_toc(u8.constData(), &raw, err, sizeof(err)) != ZLAF_OK || raw.audio_track_count <= 0) {
                out->state = QStringLiteral("empty");
                return;
            }
            out->toc.device = dev;
            out->toc.audio_leadout_lba = raw.audio_leadout_lba;
            out->toc.raw_leadout_lba = raw.raw_leadout_lba;
            out->toc.musicbrainz_disc_id = QString::fromUtf8(raw.musicbrainz_disc_id);
            out->toc.cddb_disc_id = QString::fromUtf8(raw.cddb_disc_id);
            out->toc.ctdb_toc = QString::fromUtf8(raw.ctdb_toc);
            for (int i = 0; i < raw.track_count; ++i) {
                if (raw.tracks[i].is_data) continue;
                out->toc.tracks.push_back(CdTrackEntry{
                    raw.tracks[i].track_number,
                    raw.tracks[i].start_lba,
                    raw.tracks[i].sectors,
                    raw.tracks[i].duration_sec,
                    {}
                });
            }
            out->state = (out->toc.signature() == prev_sig) ? QStringLiteral("unchanged") : QStringLiteral("new");
        },
        [this, expected_epoch, dev, out]() {
            if (out->state == QStringLiteral("busy") || disc_epoch_ != expected_epoch || drives_->currentText().trimmed() != dev) {
                return;
            }
            if (out->state == QStringLiteral("unchanged")) {
                last_toc_signature_ = detected_signature_;
                return;
            }
            if (out->state == QStringLiteral("drives")) {
                if (out->drives.isEmpty()) return;
                const QStringList prev_drives = combo_item_texts(drives_);
                if (prev_drives == out->drives) return;
                if (!syncComboItemsIfChanged(drives_, out->drives)) return;
                if (on_disc_state_changed_) on_disc_state_changed_();
                emit media_->status(QStringLiteral("Found %1 optical drives; monitoring %2.").arg(out->drives.size()).arg(out->drives.first()));
                if (!media_->is_closing()) QTimer::singleShot(0, this, &DiscPage::poll_disc);
                return;
            }
            if (out->state == QStringLiteral("error")) {
                if (out->error != monitor_error_ && !out->error.isEmpty()) {
                    monitor_error_ = out->error;
                    emit media_->status(QStringLiteral("Automatic CD detection failed: %1").arg(out->error));
                }
                return;
            }
            monitor_error_.clear();
            if (out->state == QStringLiteral("empty")) {
                if (!detected_signature_.isEmpty() || toc_) {
                    detected_signature_.clear();
                    clear_disc(dev);
                    emit media_->status(QStringLiteral("Audio CD removed."));
                }
            } else if (out->state == QStringLiteral("new")) {
                detected_signature_ = out->toc.signature();
                last_toc_signature_ = detected_signature_;
                disc_loaded(out->toc, auto_detect_ && auto_detect_->isChecked());
                if (!auto_metadata_ || auto_metadata_->isChecked()) {
                    start_auto_lookup_for_toc(out->toc, metadata_generation_);
                }
            }
        }
    );
}

void DiscPage::eject() {
    const QString dev = drives_->currentText().trimmed();
    if (dev.isEmpty()) {
        emit media_->job_failed(QStringLiteral("Select an optical drive first."));
        return;
    }
    media_->cancel_job(QStringLiteral("AutoCdLookup"));
    media_->cancel_job(QStringLiteral("DiscMonitor"));
    if (media_->uses_cd_device(dev)) {
        media_->release_cd_device(dev);
    }
    detected_signature_.clear();
    clear_disc(dev);

    auto detail = std::make_shared<QString>();
    media_->run_job(
        QStringLiteral("Task"),
        [dev, detail](CancellationToken &, const std::function<void(const QString &)> &, QString &err_out) {
            QString busy;
            if (!try_claim_optical_drive(dev, QStringLiteral("eject"), &busy)) {
                err_out = QStringLiteral("Optical drive %1 is busy (%2).").arg(dev, busy);
                return;
            }
            char err[512]{};
            const QByteArray u8 = dev.toUtf8();
            const int rc = zlaf_cd_tray_control(u8.constData(), 1 /* eject */, err, sizeof(err));
            release_optical_drive(dev, QStringLiteral("eject"));
            if (rc != ZLAF_OK) {
                err_out = err[0] ? QString::fromUtf8(err) : QStringLiteral("Could not eject optical drive %1.").arg(dev);
                return;
            }
            *detail = QStringLiteral("Tray opened");
        },
        [this, dev, detail]() {
            detected_signature_.clear();
            clear_disc(dev);
            emit media_->status(QStringLiteral("Ejected %1: %2").arg(dev, *detail));
        }
    );
}

void DiscPage::rip() {
    if (!toc_) {
        emit media_->job_failed(QStringLiteral("Scan an audio CD first."));
        return;
    }
    std::vector<std::pair<CdTrackEntry, QString>> selected;
    for (size_t row = 0; row < toc_->tracks.size(); ++row) {
        auto *chk = table_->item(static_cast<int>(row), 0);
        if (chk && chk->checkState() == Qt::Checked) {
            QString ttl;
            if (auto *cell = table_->item(static_cast<int>(row), 3)) ttl = cell->text().trimmed();
            selected.emplace_back(toc_->tracks[row], ttl);
        }
    }
    if (selected.empty()) {
        emit media_->job_failed(QStringLiteral("Select at least one audio track."));
        return;
    }
    const QString output_root = output_->text().trimmed();
    if (output_root.isEmpty()) {
        emit media_->job_failed(QStringLiteral("Choose an output folder first."));
        return;
    }
    if (media_->uses_cd_device(toc_->device)) {
        emit media_->job_failed(QStringLiteral("Stop direct CD playback on %1 before starting a CD rip.").arg(toc_->device));
        return;
    }

    const CdDiscToc toc_snap = *toc_;
    const bool is_7z = selected_output_format() == QStringLiteral("7zlaf");
    const bool is_fast = selected_read_mode() == QStringLiteral("fast");
    const QString backend_id = selected_encoder_backend();
    const QString profile_name = resolve_effective_encoder_profile(backend_id, profile_->currentText());
    const int read_offset = read_offset_spin_->value();
    const bool want_c2 = use_c2_ && use_c2_->isChecked();
    const bool want_ctdb = use_ctdb_ && use_ctdb_->isChecked();
    const bool want_log = save_log_ && save_log_->isChecked();
    const bool want_eject = auto_eject_ && auto_eject_->isChecked();
    const bool want_autoload = autoload_ && autoload_->isChecked();
    const bool want_art = embed_art_ && embed_art_->isChecked();
    const bool want_sidecar = sidecar_cover_art_enabled(settings_);
    const QByteArray art_bytes = (want_art || want_sidecar) ? disc_artwork_ : QByteArray();
    const QString artist = artist_entry_->text().trimmed();
    const QString album = album_entry_->text().trimmed();
    const QString year = year_entry_->text().trimmed();
    /* Freeze album output directory at Start Rip so mid-rip edits cannot split tracks. */
    const QString album_folder = cd_album_subfolder_name(album, toc_snap.musicbrainz_disc_id, 1, 1);
    const QString album_output_dir = QDir(output_root).filePath(album_folder);
    if (settings_) {
        settings_->setValue(QStringLiteral("cd_ripper/output_root"), output_root);
    }

    if (want_ctdb && selected.size() != toc_snap.tracks.size()) {
        emit media_->job_failed(QStringLiteral(
            "CTDB whole-disc verification requires all audio tracks on the disc to be selected; "
            "select all tracks or disable 'CTDB whole-disc verify and Reed-Solomon repair' in Settings > CD ripper."
        ));
        return;
    }

    auto created_files = std::make_shared<QStringList>();
    auto summary_out = std::make_shared<QString>();
    auto ejected_out = std::make_shared<bool>(false);

    media_->run_job(
        QStringLiteral("Task"),
        [=](CancellationToken &cancel, const std::function<void(const QString &)> &progress, QString &err_out) {
            if (want_ctdb && selected.size() != toc_snap.tracks.size()) {
                err_out = QStringLiteral(
                    "CTDB whole-disc verification requires all audio tracks on the disc to be selected; "
                    "select all tracks or disable 'CTDB whole-disc verify and Reed-Solomon repair' in Settings > CD ripper."
                );
                return;
            }

            QString busy;
            if (!try_claim_optical_drive(toc_snap.device, QStringLiteral("CD rip"), &busy)) {
                err_out = QStringLiteral("Optical drive %1 is busy (%2).").arg(toc_snap.device, busy);
                return;
            }
            bool drive_released = false;
            auto rel_guard = [&]() {
                if (!drive_released) {
                    release_optical_drive(toc_snap.device, QStringLiteral("CD rip"));
                    drive_released = true;
                }
            };

            QDir dir(album_output_dir);
            if (!dir.exists() && !QDir().mkpath(album_output_dir)) {
                rel_guard();
                err_out = QStringLiteral("Cannot create album output folder: %1").arg(album_output_dir);
                return;
            }

            QString sidecar_basename;
            if (want_sidecar && is_7z && !art_bytes.isEmpty()) {
                QString sc_err;
                sidecar_basename = write_sidecar_7zart(album_output_dir, art_bytes, album, &sc_err);
                if (sidecar_basename.isEmpty()) {
                    rel_guard();
                    err_out = sc_err.isEmpty() ? QStringLiteral("Failed to write cover.7zart sidecar") : sc_err;
                    return;
                }
            }

            /* Pre-check non-overwrite and duplicate target filenames for all selected tracks */
            QSet<QString> planned_targets;
            for (const auto &[tr, ttl] : selected) {
                const QString dst = dir.filePath(cd_rip_track_filename(tr.track_number, is_7z, ttl));
                const QString dst_key = dst.toCaseFolded();
                if (planned_targets.contains(dst_key)) {
                    rel_guard();
                    err_out = QStringLiteral("Track titles produce duplicate output filename: %1").arg(QFileInfo(dst).fileName());
                    return;
                }
                planned_targets.insert(dst_key);
                if (QFileInfo::exists(dst)) {
                    rel_guard();
                    err_out = QStringLiteral("Output already exists (refusing to overwrite): %1").arg(QDir::toNativeSeparators(dst));
                    return;
                }
            }
            const QString log_dst = dir.filePath(QStringLiteral("rip_log.txt"));
            if (want_log && QFileInfo::exists(log_dst)) {
                rel_guard();
                err_out = QStringLiteral("rip_log.txt already exists in output folder: %1").arg(QDir::toNativeSeparators(log_dst));
                return;
            }

            const QByteArray dev_u8 = toc_snap.device.toUtf8();
            if (want_c2) {
                zlaf_cd_c2_probe_t probe{};
                if (zlaf_cd_probe_c2(dev_u8.constData(), selected.front().first.start_lba, &probe) != ZLAF_OK || !probe.supported) {
                    rel_guard();
                    err_out = QStringLiteral(
                        "CD C2 error pointers unavailable: %1. No silent fallback was used; disable 'C2 error pointers' in Settings > CD ripper."
                    ).arg(QString::fromUtf8(probe.detail[0] ? probe.detail : "drive rejected the probe"));
                    return;
                }
            }

            QTemporaryDir stage_dir(dir.filePath(QStringLiteral(".zlaf_cd_stage_XXXXXX")));
            if (!stage_dir.isValid()) {
                rel_guard();
                err_out = QStringLiteral("Cannot create temporary staging folder inside: %1")
                              .arg(QDir::toNativeSeparators(album_output_dir));
                return;
            }
            const QDir stage_qdir(stage_dir.path());

            QStringList log_lines;
            log_lines << QStringLiteral("7ZLAF Studio Native C++23 CD Rip Log — %1").arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
            log_lines << QStringLiteral("Drive: %1 | DiscID: %2 | Mode: %3 | C2: %4 | CTDB: %5 | Offset: %6 samples")
                             .arg(toc_snap.device,
                                  toc_snap.musicbrainz_disc_id,
                                  is_fast ? QStringLiteral("Fast/Burst") : QStringLiteral("Secure"),
                                  want_c2 ? QStringLiteral("Yes") : QStringLiteral("No"),
                                  want_ctdb ? QStringLiteral("Yes") : QStringLiteral("No"))
                             .arg(read_offset);

            auto publish_staged_track = [&](const CdTrackEntry &tr,
                                            const QString &ttl,
                                            const QString &src_wav_path,
                                            const zlaf_cd_rip_result_t &rstats) -> bool {
                const QString final_title = ttl.isEmpty()
                                                ? QStringLiteral("Track %1").arg(tr.track_number, 2, 10, QLatin1Char('0'))
                                                : ttl;
                const QString dst_path = dir.filePath(cd_rip_track_filename(tr.track_number, is_7z, ttl));
                const QByteArray wav_u8 = src_wav_path.toUtf8();

                QMap<QString, QString> tmap;
                tmap[QStringLiteral("title")] = final_title;
                if (!artist.isEmpty()) tmap[QStringLiteral("artist")] = artist;
                if (!album.isEmpty()) tmap[QStringLiteral("album")] = album;
                if (!year.isEmpty()) tmap[QStringLiteral("year")] = year;
                tmap[QStringLiteral("tracknumber")] = QString::number(tr.track_number);

                if (is_7z) {
                    progress(QStringLiteral("Encoding & verifying .7ZLAF track %1...").arg(tr.track_number));
                    const QByteArray tjson = build_tags_json(tmap);
                    const QByteArray bid_u8 = backend_id.toUtf8();
                    const QByteArray prof_u8 = profile_name.toUtf8();
                    const QByteArray dst_u8 = dst_path.toUtf8();

                    zlaf_encode_options_t eopts{};
                    eopts.backend = bid_u8.constData();
                    eopts.classic_profile = prof_u8.constData();
                    eopts.tags_json = tjson.constData();
                    const QByteArray art_file_u8 = sidecar_basename.toUtf8();
                    if (!art_bytes.isEmpty()) {
                        eopts.artwork_data = reinterpret_cast<const uint8_t *>(art_bytes.constData());
                        eopts.artwork_len = static_cast<size_t>(art_bytes.size());
                    }
                    if (want_sidecar && !sidecar_basename.isEmpty()) {
                        eopts.art_file = art_file_u8.constData();
                    }
                    eopts.cancel_flag = &cancel.c_flag;
                    eopts.cd_track_number = tr.track_number;
                    attach_encoder_log_events(eopts, media_);
                    zlaf_encode_stats_t estats{};
                    const int erc = zlaf_encode_wav_to_v5_file(wav_u8.constData(), dst_u8.constData(), 0, &eopts, &estats);
                    QFile::remove(src_wav_path);
                    if (erc != ZLAF_OK) {
                        if (!cancel.is_cancelled()) {
                            err_out = QStringLiteral(".7ZLAF encode failed on track %1 (%2).")
                                          .arg(tr.track_number)
                                          .arg(QString::fromUtf8(zlaf_status_message(erc)));
                        }
                        return false;
                    }
                } else {
                    zlaf_media_tags_t mt{};
                    std::strncpy(mt.title, final_title.toUtf8().constData(), sizeof(mt.title) - 1);
                    std::strncpy(mt.artist, artist.toUtf8().constData(), sizeof(mt.artist) - 1);
                    std::strncpy(mt.album, album.toUtf8().constData(), sizeof(mt.album) - 1);
                    std::strncpy(mt.year, year.toUtf8().constData(), sizeof(mt.year) - 1);
                    std::strncpy(mt.track_number, QByteArray::number(tr.track_number).constData(), sizeof(mt.track_number) - 1);
                    mt.artwork_data = art_bytes.isEmpty() ? nullptr : const_cast<uint8_t *>(reinterpret_cast<const uint8_t *>(art_bytes.constData()));
                    mt.artwork_len = static_cast<size_t>(art_bytes.size());
                    const int tag_rc = zlaf_write_media_tags(wav_u8.constData(), &mt, 1, art_bytes.isEmpty() ? 0 : 1, 0);
                    if (tag_rc != ZLAF_OK) {
                        QFile::remove(src_wav_path);
                        err_out = QStringLiteral("Failed writing WAV metadata/artwork on track %1 (%2).")
                                      .arg(tr.track_number)
                                      .arg(QString::fromUtf8(zlaf_status_message(tag_rc)));
                        return false;
                    }
                    if (!QFile::rename(src_wav_path, dst_path)) {
                        QFile::remove(src_wav_path);
                        err_out = QStringLiteral("Could not publish WAV output: %1").arg(dst_path);
                        return false;
                    }
                }

                created_files->push_back(dst_path);
                log_lines << QStringLiteral("Track %1: %2; sectors %3; CRC32 0x%4; retries %5; C2 stitched %6")
                                 .arg(tr.track_number, 2, 10, QLatin1Char('0'))
                                 .arg(QFileInfo(dst_path).fileName())
                                 .arg(rstats.sectors_ripped)
                                 .arg(rstats.crc32, 8, 16, QLatin1Char('0'))
                                 .arg(rstats.retries)
                                 .arg(rstats.c2_stitched_sectors);
                return true;
            };

            QString ctdb_summary_clause;

            if (want_ctdb) {
                QStringList toc_parts;
                std::vector<int32_t> track_start_lbas;
                track_start_lbas.reserve(toc_snap.tracks.size());
                for (const auto &t : toc_snap.tracks) {
                    toc_parts << QString::number(t.start_lba);
                    track_start_lbas.push_back(t.start_lba);
                }
                toc_parts << QString::number(toc_snap.audio_leadout_lba);
                const QString ctdb_toc = !toc_snap.ctdb_toc.trimmed().isEmpty()
                                             ? toc_snap.ctdb_toc.trimmed()
                                             : toc_parts.join(QLatin1Char(':'));
                if (ctdb_toc.isEmpty()) {
                    rel_guard();
                    err_out = QStringLiteral("Disc TOC is missing CTDB layout offsets; rescan the audio CD or disable CTDB verification.");
                    return;
                }

                std::vector<QString> staged_wavs(selected.size());
                std::vector<QString> repaired_wavs(selected.size());
                std::vector<zlaf_cd_rip_result_t> rip_results(selected.size());
                bool any_unrecovered = false;

                for (size_t idx = 0; idx < selected.size(); ++idx) {
                    if (cancel.is_cancelled()) {
                        rel_guard();
                        return;
                    }
                    const auto &[tr, ttl] = selected[idx];
                    const QString final_title = ttl.isEmpty()
                                                    ? QStringLiteral("Track %1").arg(tr.track_number, 2, 10, QLatin1Char('0'))
                                                    : ttl;
                    staged_wavs[idx] = stage_qdir.filePath(QStringLiteral("stage_track_%1.wav").arg(tr.track_number, 2, 10, QLatin1Char('0')));
                    repaired_wavs[idx] = stage_qdir.filePath(QStringLiteral("repaired_track_%1.wav").arg(tr.track_number, 2, 10, QLatin1Char('0')));

                    progress(QStringLiteral("Staging track %1/%2 (%3) for CTDB whole-disc verification...")
                                 .arg(idx + 1)
                                 .arg(selected.size())
                                 .arg(final_title));

                    zlaf_cd_rip_options_t ropts{};
                    ropts.read_mode = is_fast ? ZLAF_CD_READ_FAST : ZLAF_CD_READ_SECURE;
                    ropts.use_c2 = want_c2 ? 1 : 0;
                    ropts.read_offset_samples = read_offset;
                    /* Allow staging damaged sectors strictly inside QTemporaryDir so CTDB GF(2^16) RS can attempt exact repair */
                    ropts.allow_concealment = 1;
                    ropts.output_format = ZLAF_CD_OUT_WAV;
                    ropts.overwrite = 1;
                    ropts.cancel_flag = &cancel.c_flag;

                    char rerr[512]{};
                    const QByteArray wav_u8 = staged_wavs[idx].toUtf8();
                    const int rc = zlaf_cd_rip_track(
                        dev_u8.constData(),
                        tr.start_lba,
                        tr.start_lba + tr.sectors,
                        toc_snap.audio_leadout_lba,
                        wav_u8.constData(),
                        &ropts,
                        &rip_results[idx],
                        rerr,
                        sizeof(rerr)
                    );
                    if (rc != ZLAF_OK) {
                        rel_guard();
                        if (!cancel.is_cancelled()) {
                            err_out = rerr[0] ? QString::fromUtf8(rerr) : QStringLiteral("CD rip failed on track %1.").arg(tr.track_number);
                        }
                        return;
                    }
                    if (rip_results[idx].concealed_sectors > 0 || rip_results[idx].c2_unresolved_sectors > 0) {
                        any_unrecovered = true;
                    }
                }

                if (cancel.is_cancelled()) {
                    rel_guard();
                    return;
                }

                std::vector<QByteArray> staged_u8(selected.size());
                std::vector<QByteArray> repaired_u8(selected.size());
                std::vector<const char *> staged_ptrs(selected.size());
                std::vector<const char *> repaired_ptrs(selected.size());
                for (size_t idx = 0; idx < selected.size(); ++idx) {
                    staged_u8[idx] = staged_wavs[idx].toUtf8();
                    repaired_u8[idx] = repaired_wavs[idx].toUtf8();
                    staged_ptrs[idx] = staged_u8[idx].constData();
                    repaired_ptrs[idx] = repaired_u8[idx].constData();
                }

                auto ctdb_prog = [](const char *msg, void *ud) {
                    auto *fn = static_cast<const std::function<void(const QString &)> *>(ud);
                    if (fn && msg && msg[0]) (*fn)(QString::fromUtf8(msg));
                };

                progress(QStringLiteral("Querying CUETools Database (db.cue.tools) for whole-disc verification..."));
                const QByteArray ctdb_toc_u8 = ctdb_toc.toUtf8();
                zlaf_ctdb_result_t ctdb_res{};
                const int ctdb_rc = zlaf_ctdb_verify_and_repair_disc(
                    ctdb_toc_u8.constData(),
                    staged_ptrs.data(),
                    repaired_ptrs.data(),
                    selected.size(),
                    track_start_lbas.data(),
                    nullptr,
                    0,
                    read_offset,
                    1 /* fuzzy */,
                    ctdb_prog,
                    const_cast<void *>(static_cast<const void *>(&progress)),
                    &cancel.c_flag,
                    &ctdb_res
                );

                if (cancel.is_cancelled() || ctdb_rc == ZLAF_ERR_CANCELLED) {
                    rel_guard();
                    return;
                }

                const QString ctdb_status = ctdb_res.status[0]
                                                ? QString::fromUtf8(ctdb_res.status).trimmed()
                                                : QStringLiteral("CTDB unverified");
                const QString ctdb_detail = QString::fromUtf8(ctdb_res.detail).trimmed();

                if (ctdb_rc != ZLAF_OK || !ctdb_res.verified || (any_unrecovered && !ctdb_res.repaired)) {
                    rel_guard();
                    QString reason;
                    if (ctdb_rc == ZLAF_OK && ctdb_res.verified && any_unrecovered && !ctdb_res.repaired) {
                        reason = QStringLiteral(
                            "Unrecovered sector errors occurred outside CTDB CRC coverage without Reed-Solomon parity repair"
                        );
                    } else if (!ctdb_detail.isEmpty() && ctdb_detail != ctdb_status) {
                        reason = QStringLiteral("%1 (%2)").arg(ctdb_status, ctdb_detail);
                    } else if (ctdb_res.status[0]) {
                        reason = ctdb_status;
                    } else {
                        reason = QString::fromUtf8(zlaf_status_message(ctdb_rc));
                    }
                    err_out = QStringLiteral(
                        "CTDB whole-disc verification failed: %1. Staged files were removed and no unverified tracks were published. "
                        "Disable 'CTDB whole-disc verify and Reed-Solomon repair' in Settings > CD ripper if you want to save unverified rips."
                    ).arg(reason);
                    return;
                }

                const QString ctdb_log_line = (ctdb_res.repaired && !ctdb_detail.isEmpty())
                                                  ? QStringLiteral("CTDB: %1 (offset %2 samples) — %3")
                                                        .arg(ctdb_status)
                                                        .arg(ctdb_res.detected_offset)
                                                        .arg(ctdb_detail)
                                                  : QStringLiteral("CTDB: %1 (offset %2 samples)")
                                                        .arg(ctdb_status)
                                                        .arg(ctdb_res.detected_offset);
                log_lines << ctdb_log_line;
                ctdb_summary_clause = QStringLiteral(" [%1]").arg(ctdb_log_line);

                for (size_t idx = 0; idx < selected.size(); ++idx) {
                    if (cancel.is_cancelled()) {
                        rel_guard();
                        return;
                    }
                    const QString publish_wav = (ctdb_res.repaired && QFileInfo::exists(repaired_wavs[idx]))
                                                    ? repaired_wavs[idx]
                                                    : staged_wavs[idx];
                    if (!publish_staged_track(selected[idx].first, selected[idx].second, publish_wav, rip_results[idx])) {
                        rel_guard();
                        return;
                    }
                }
            } else {
                for (size_t idx = 0; idx < selected.size(); ++idx) {
                    if (cancel.is_cancelled()) break;
                    const auto &[tr, ttl] = selected[idx];
                    const QString final_title = ttl.isEmpty()
                                                    ? QStringLiteral("Track %1").arg(tr.track_number, 2, 10, QLatin1Char('0'))
                                                    : ttl;
                    const QString tmp_wav = stage_qdir.filePath(QStringLiteral("stage_track_%1.wav").arg(tr.track_number, 2, 10, QLatin1Char('0')));
                    QFile::remove(tmp_wav);

                    progress(QStringLiteral("Ripping track %1/%2 (%3)...").arg(idx + 1).arg(selected.size()).arg(final_title));

                    zlaf_cd_rip_options_t ropts{};
                    ropts.read_mode = is_fast ? ZLAF_CD_READ_FAST : ZLAF_CD_READ_SECURE;
                    ropts.use_c2 = want_c2 ? 1 : 0;
                    ropts.read_offset_samples = read_offset;
                    ropts.allow_concealment = 0;
                    ropts.output_format = ZLAF_CD_OUT_WAV;
                    ropts.overwrite = 1;
                    ropts.cancel_flag = &cancel.c_flag;

                    zlaf_cd_rip_result_t rstats{};
                    char rerr[512]{};
                    const QByteArray wav_u8 = tmp_wav.toUtf8();
                    const int rc = zlaf_cd_rip_track(
                        dev_u8.constData(),
                        tr.start_lba,
                        tr.start_lba + tr.sectors,
                        toc_snap.audio_leadout_lba,
                        wav_u8.constData(),
                        &ropts,
                        &rstats,
                        rerr,
                        sizeof(rerr)
                    );
                    if (rc != ZLAF_OK) {
                        QFile::remove(tmp_wav);
                        rel_guard();
                        if (!cancel.is_cancelled()) {
                            err_out = rerr[0] ? QString::fromUtf8(rerr) : QStringLiteral("CD rip failed on track %1.").arg(tr.track_number);
                        }
                        return;
                    }

                    if (!publish_staged_track(tr, ttl, tmp_wav, rstats)) {
                        rel_guard();
                        return;
                    }
                }
            }

            if (want_log && !cancel.is_cancelled()) {
                QFile lf(log_dst);
                if (lf.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                    lf.write((log_lines.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8());
                    lf.close();
                }
            }

            if (want_eject && !cancel.is_cancelled()) {
                char eerr[256]{};
                if (zlaf_cd_tray_control(dev_u8.constData(), 1, eerr, sizeof(eerr)) == ZLAF_OK) {
                    *ejected_out = true;
                }
            }
            rel_guard();

            const auto spec = get_encoder_backend_spec(backend_id);
            *summary_out = (is_7z
                                ? QStringLiteral("Ripped %1 track(s) to .7ZLAF (%2, %3).").arg(created_files->size()).arg(profile_name, spec.short_label)
                                : QStringLiteral("Ripped %1 track(s) to WAV.").arg(created_files->size())) +
                           ctdb_summary_clause;
        },
        [this, toc_snap, want_autoload, created_files, summary_out, ejected_out]() {
            if (want_autoload && add_files_to_queue_ && !created_files->isEmpty()) {
                add_files_to_queue_(*created_files);
            }
            if (*ejected_out) {
                detected_signature_.clear();
                clear_disc(toc_snap.device);
            }
            emit media_->status(*summary_out);
        }
    );
}

/* ================= ConversionPage (Single Track & Batch Folder) ================= */

ConversionPage::ConversionPage(
    MediaController *media,
    bool batch,
    QComboBox *encoder_backend_combo,
    QCheckBox *embed_art,
    QCheckBox *override_tags,
    QCheckBox *autoload,
    QCheckBox *online_missing,
    std::function<void(const QStringList &)> add_files_to_queue,
    QWidget *parent
) : QWidget(parent),
    media_(media),
    batch_(batch),
    encoder_backend_combo_(encoder_backend_combo),
    embed_art_(embed_art),
    override_tags_(override_tags),
    autoload_(autoload),
    online_missing_(online_missing),
    add_files_to_queue_(std::move(add_files_to_queue)) {
    hydrator_ = new MetadataHydrator(this);

    auto *layout = new QVBoxLayout(this);
    auto *title = new QLabel(batch_ ? QStringLiteral("Batch album conversion") : QStringLiteral("Single-track conversion"));
    title->setObjectName(QStringLiteral("title"));
    layout->addWidget(title);

    encoder_notice_ = new QLabel();
    encoder_notice_->setObjectName(batch_ ? QStringLiteral("batchEncoderNotice") : QStringLiteral("singleEncoderNotice"));
    encoder_notice_->setWordWrap(true);
    layout->addWidget(encoder_notice_);

    auto *form = new QFormLayout();
    source_ = add_path_field(form, batch_ ? QStringLiteral("Source folder") : QStringLiteral("Audio file"), [this]() { browse_source(); });
    output_ = add_path_field(form, batch_ ? QStringLiteral("Output folder") : QStringLiteral("Output .7ZLAF file"), [this]() { browse_output(); }, false);

    profile_label_ = new QLabel(QStringLiteral("Compression profile"));
    profile_ = new QComboBox();
    profile_->setObjectName(batch_ ? QStringLiteral("batchProfile") : QStringLiteral("singleProfile"));
    profile_->addItems({QStringLiteral("Fast"), QStringLiteral("Aggressive"), QStringLiteral("Insane")});
    form->addRow(profile_label_, profile_);

    if (!batch_) {
        title_edit_ = new QLineEdit();
        form->addRow(QStringLiteral("Title override (optional)"), title_edit_);
    }
    artist_edit_ = new QLineEdit();
    form->addRow(batch_ ? QStringLiteral("Artist override") : QStringLiteral("Artist override (optional)"), artist_edit_);
    album_edit_ = new QLineEdit();
    form->addRow(batch_ ? QStringLiteral("Album override") : QStringLiteral("Album override (optional)"), album_edit_);
    year_edit_ = new QLineEdit();
    form->addRow(batch_ ? QStringLiteral("Year override") : QStringLiteral("Year override (optional)"), year_edit_);
    if (title_edit_) {
        connect(title_edit_, &QLineEdit::textEdited, this, [this](const QString &v) {
            title_user_dirty_ = true;
            if (hydrator_) {
                MetadataHydrator::upgrade_field(hydrated_.title, v, MetaProvenance::UserEdited);
                hydrator_->mark_user_edited(hydrated_, true, false, false, false, false);
            }
        });
    }
    connect(artist_edit_, &QLineEdit::textEdited, this, [this](const QString &v) {
        artist_user_dirty_ = true;
        if (hydrator_) {
            MetadataHydrator::upgrade_field(hydrated_.artist, v, MetaProvenance::UserEdited);
            hydrator_->mark_user_edited(hydrated_, false, true, false, false, false);
        }
    });
    connect(album_edit_, &QLineEdit::textEdited, this, [this](const QString &v) {
        album_user_dirty_ = true;
        if (hydrator_) {
            MetadataHydrator::upgrade_field(hydrated_.album, v, MetaProvenance::UserEdited);
            hydrator_->mark_user_edited(hydrated_, false, false, true, false, false);
        }
    });
    connect(year_edit_, &QLineEdit::textEdited, this, [this](const QString &v) {
        year_user_dirty_ = true;
        if (hydrator_) {
            MetadataHydrator::upgrade_field(hydrated_.year, v, MetaProvenance::UserEdited);
            hydrator_->mark_user_edited(hydrated_, false, false, false, true, false);
        }
    });

    if (batch_) {
        const bool ov_en = override_tags_ && override_tags_->isChecked();
        artist_edit_->setEnabled(ov_en);
        album_edit_->setEnabled(ov_en);
        year_edit_->setEnabled(ov_en);
        if (override_tags_) {
            connect(override_tags_, &QCheckBox::toggled, this, [this](bool) { update_buttons(); });
        }
    }

    artwork_edit_ = add_path_field(form, QStringLiteral("Album artwork (optional)"), [this]() { browse_artwork(); });
    layout->addLayout(form);

    if (batch_) {
        recursive_ = new QCheckBox(QStringLiteral("Include subfolders (existing outputs are skipped)"));
        recursive_->setChecked(true);
        layout->addWidget(recursive_);
    }

    artwork_status_ = new QLabel(QStringLiteral("No replacement artwork selected; embedded/source-folder artwork is preserved."));
    artwork_status_->setWordWrap(true);
    layout->addWidget(artwork_status_);

    auto *lookup_row = new QHBoxLayout();
    lookup_button_ = new QPushButton(QStringLiteral("Look up missing metadata and album art online"));
    connect(lookup_button_, &QPushButton::clicked, this, &ConversionPage::lookup_missing_online);
    lookup_row->addWidget(lookup_button_, 1);

    manual_search_toggle_ = new QPushButton(QStringLiteral("Manual online search..."));
    manual_search_toggle_->setCheckable(true);
    lookup_row->addWidget(manual_search_toggle_, 1);
    layout->addLayout(lookup_row);

    const QString prefix = batch_ ? QStringLiteral("batch") : QStringLiteral("single");
    manual_search_ = new ManualMetadataSearchWidget(
        media_,
        batch_ ? QStringLiteral("batch") : QStringLiteral("single"),
        prefix,
        [this](const OnlineMetadataCandidate &c, const QByteArray &art) { apply_manual_metadata(c, art); },
        [this]() {
            QStringList p;
            if (!artist_edit_->text().trimmed().isEmpty()) p << artist_edit_->text().trimmed();
            if (title_edit_ && !title_edit_->text().trimmed().isEmpty()) p << title_edit_->text().trimmed();
            if (!album_edit_->text().trimmed().isEmpty()) p << album_edit_->text().trimmed();
            if (p.isEmpty() && !source_->text().trimmed().isEmpty()) {
                p << QFileInfo(source_->text().trimmed()).completeBaseName();
            }
            return p.join(QLatin1Char(' '));
        },
        {},
        [this]() { return !embed_art_ || embed_art_->isChecked(); }
    );
    manual_search_->setVisible(false);
    layout->addWidget(manual_search_);
    connect(manual_search_toggle_, &QPushButton::toggled, this, [this](bool checked) {
        manual_search_->setVisible(checked);
        if (checked) manual_search_->seed_default_query_if_empty();
    });

    auto *note = new QLabel(batch_
                                ? QStringLiteral(
                                      "Existing tags and artwork are copied when enabled in Settings. Choose a replacement cover, use exact missing-tag lookup, "
                                      "or open Manual online search to preview multiple candidates and explicitly replace metadata/cover art. "
                                      "Batch lookup and manual apply set common Artist/Album/Year and cover art while preserving per-track titles."
                                  )
                                : QStringLiteral(
                                      "Existing tags and artwork are copied when enabled in Settings. Choose a replacement cover, use exact missing-tag lookup, "
                                      "or open Manual online search to preview multiple candidates and explicitly replace metadata/cover art. "
                                      "Single-track lookup fills missing album/year; manual search lets you choose any track/album match."
                                  ));
    note->setWordWrap(true);
    layout->addWidget(note);

    start_button_ = new QPushButton(batch_ ? QStringLiteral("Start conversion") : QStringLiteral("Encode to .7ZLAF"));
    connect(start_button_, &QPushButton::clicked, this, &ConversionPage::start_encode);
    layout->addWidget(start_button_);

    cancel_button_ = new QPushButton(QStringLiteral("Cancel operation"));
    cancel_button_->setEnabled(false);
    connect(cancel_button_, &QPushButton::clicked, media_, &MediaController::cancel_jobs);
    layout->addWidget(cancel_button_);
    layout->addStretch();

    if (encoder_backend_combo_) {
        connect(encoder_backend_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { refresh_encoder_notice(); });
    }
    connect(media_, &MediaController::changed, this, &ConversionPage::update_buttons);
    refresh_encoder_notice();
    update_buttons();
}

QString ConversionPage::selected_encoder_backend() const {
    if (encoder_backend_combo_) {
        return normalize_encoder_backend_id(encoder_backend_combo_->currentData().toString());
    }
    return QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD);
}

void ConversionPage::refresh_encoder_notice() {
    const QString bid = selected_encoder_backend();
    const QString budget = format_encoder_budget_notice(bid);
    const QString gen = encoder_generation_ui_label(bid);
    const QString container = encoder_container_ui_label(bid);
    encoder_notice_->setText(
        QStringLiteral("Active encoder generation: %1 (writes %2 container).\n")
            .arg(gen, container) +
        budget +
        QStringLiteral(" Existing files are never overwritten.\nCancellation stops worker pools and cleans staging buffers promptly; completed files are retained.")
    );
    if (start_button_) {
        start_button_->setToolTip(
            QStringLiteral("Encode to %1 with %2 encoder provenance.").arg(container, gen)
        );
    }
    update_buttons();
}

void ConversionPage::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    update_buttons();
}

void ConversionPage::update_buttons() {
    const bool busy = media_->has_job(QStringLiteral("Task"));
    /* Override checkbox lives in Settings; keep artist/album/year enablement in sync even
     * when Batch Converter is hidden so Settings toggles and self-tests take effect. */
    if (batch_) {
        const bool ov_en = !busy && override_tags_ && override_tags_->isChecked();
        setEnabledIfChanged(artist_edit_, ov_en);
        setEnabledIfChanged(album_edit_, ov_en);
        setEnabledIfChanged(year_edit_, ov_en);
    }
    if (!isVisible()) return;
    const auto spec = get_encoder_backend_spec(selected_encoder_backend());
    const bool prof_en = !busy && spec.supports_profile_selection;
    setEnabledIfChanged(profile_, prof_en);
    setEnabledIfChanged(profile_label_, prof_en);
    if (!batch_) {
        if (title_edit_) setEnabledIfChanged(title_edit_, !busy);
        setEnabledIfChanged(artist_edit_, !busy);
        setEnabledIfChanged(album_edit_, !busy);
        setEnabledIfChanged(year_edit_, !busy);
    }
    setEnabledIfChanged(start_button_, !busy);
    setEnabledIfChanged(lookup_button_, !busy);
    setEnabledIfChanged(manual_search_toggle_, !busy);
    setEnabledIfChanged(cancel_button_, busy || media_->has_job(QStringLiteral("ManualArtPreview")));
    manual_search_->update_buttons();
}

void ConversionPage::browse_source() {
    if (batch_) {
        const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Select source album folder"), default_music_folder());
        if (dir.isEmpty()) return;
        source_->setText(QDir::toNativeSeparators(dir));
        if (output_->text().trimmed().isEmpty()) {
            if (has_configured_default_output_folder()) {
                output_->setText(QDir::toNativeSeparators(
                    QDir(default_output_folder()).filePath(QFileInfo(dir).fileName() + QStringLiteral(" - 7ZLAF"))
                ));
            } else {
                output_->setText(QDir::toNativeSeparators(dir + QStringLiteral(" - 7ZLAF")));
            }
        }
        if (hydrator_) {
            const uint64_t gen = hydrator_->begin_session();
            hydrated_ = HydratedTrackMeta{};
            hydrated_.generation_id = gen;
            MetadataHydrator::upgrade_field(hydrated_.album, QFileInfo(dir).fileName(), MetaProvenance::FilenameHeuristic);
            title_user_dirty_ = false;
            artist_user_dirty_ = false;
            album_user_dirty_ = false;
            year_user_dirty_ = false;
            setTextIfCleanAndUnfocused(album_edit_, hydrated_.album.value, &album_user_dirty_);
        }
    } else {
        QStringList pats;
        for (const QString &ext : supported_audio_extensions()) {
            if (ext != QStringLiteral(".7zlaf")) pats << (QLatin1Char('*') + ext);
        }
        const QString file = QFileDialog::getOpenFileName(
            this,
            QStringLiteral("Select audio file to convert"),
            default_music_folder(),
            QStringLiteral("Audio files (%1);;All files (*)").arg(pats.join(QLatin1Char(' ')))
        );
        if (file.isEmpty()) return;
        source_->setText(QDir::toNativeSeparators(file));
        const QFileInfo fi(file);
        const QDir base_out_dir = has_configured_default_output_folder() ? QDir(default_output_folder()) : fi.dir();
        output_->setText(QDir::toNativeSeparators(base_out_dir.filePath(fi.completeBaseName() + QStringLiteral(".7ZLAF"))));
        title_user_dirty_ = false;
        artist_user_dirty_ = false;
        album_user_dirty_ = false;
        year_user_dirty_ = false;
        if (hydrator_) {
            const uint64_t gen = hydrator_->begin_session();
            hydrated_ = hydrator_->hydrate_from_local(file, gen);
            if (title_edit_) title_edit_->setText(hydrated_.title.value);
            artist_edit_->setText(hydrated_.artist.value);
            album_edit_->setText(hydrated_.album.value);
            year_edit_->setText(hydrated_.year.value);
            if (!hydrated_.art.bytes.isEmpty()) {
                manual_artwork_bytes_ = hydrated_.art.bytes;
                artwork_edit_->clear();
                artwork_status_->setText(QStringLiteral("Loaded artwork from %1 (%2 KB).")
                                             .arg(hydrated_.art.source)
                                             .arg(hydrated_.art.bytes.size() / 1024));
            }
        } else {
            const TrackMetadataInfo info = inspect_audio_tags_and_art(file);
            if (title_edit_) title_edit_->setText(info.tags.value(QStringLiteral("title")));
            artist_edit_->setText(info.tags.value(QStringLiteral("artist")));
            album_edit_->setText(info.tags.value(QStringLiteral("album")));
            year_edit_->setText(info.tags.value(QStringLiteral("year")));
        }
    }
}

void ConversionPage::browse_output() {
    const QString container = encoder_container_ui_label(selected_encoder_backend());
    if (batch_) {
        const QString start_dir = output_->text().trimmed().isEmpty() ? default_output_folder() : output_->text().trimmed();
        const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Select output folder"), start_dir);
        if (!dir.isEmpty()) output_->setText(QDir::toNativeSeparators(dir));
    } else {
        const QString f = QFileDialog::getSaveFileName(
            this,
            QStringLiteral("Save %1 file").arg(container),
            output_->text().trimmed().isEmpty() ? default_output_folder() : output_->text().trimmed(),
            QStringLiteral("7ZLAF Lossless Audio (*.7ZLAF *.7zlaf)")
        );
        if (!f.isEmpty()) output_->setText(QDir::toNativeSeparators(f));
    }
}

void ConversionPage::browse_artwork() {
    const QString f = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Select album artwork"),
        default_music_folder(),
        QStringLiteral("Images (*.jpg *.jpeg *.png *.webp *.gif *.bmp);;All files (*)")
    );
    if (f.isEmpty()) return;
    manual_artwork_bytes_.clear();
    artwork_edit_->setText(QDir::toNativeSeparators(f));
    artwork_status_->setText(QStringLiteral("Selected replacement artwork: %1").arg(QFileInfo(f).fileName()));
    if (hydrator_) {
        hydrator_->mark_user_edited(hydrated_, false, false, false, false, true);
    }
}

void ConversionPage::lookup_missing_online() {
    const QString src = source_->text().trimmed();
    if (src.isEmpty()) {
        emit media_->job_failed(batch_ ? QStringLiteral("Choose a source folder first.") : QStringLiteral("Choose a source audio file first."));
        return;
    }
    QString query;
    if (!artist_edit_->text().trimmed().isEmpty()) query += artist_edit_->text().trimmed() + QLatin1Char(' ');
    if (title_edit_ && !title_edit_->text().trimmed().isEmpty()) query += title_edit_->text().trimmed();
    else if (!album_edit_->text().trimmed().isEmpty()) query += album_edit_->text().trimmed();
    else query += QFileInfo(src).completeBaseName();
    query = query.trimmed();

    auto holder = std::make_shared<std::vector<OnlineMetadataCandidate>>();
    const QString mode = batch_ ? QStringLiteral("album") : QStringLiteral("single");
    const bool want_art = !embed_art_ || embed_art_->isChecked();
    const uint64_t expected_gen = hydrator_ ? hydrator_->current_generation() : 0;

    media_->run_job(
        QStringLiteral("Task"),
        [query, mode, want_art, holder](CancellationToken &cancel, const std::function<void(const QString &)> &progress, QString &err_out) {
            *holder = search_online_metadata(query, mode, QStringLiteral("itunes"), nullptr, cancel, progress);
            if (holder->empty()) {
                err_out = QStringLiteral("No online metadata matches found for '%1'.").arg(query);
                return;
            }
            if (want_art && !holder->front().art_urls.isEmpty()) {
                progress(QStringLiteral("Downloading cover artwork..."));
                holder->front().art_bytes = download_first_available_artwork(holder->front().art_urls, cancel);
            }
        },
        [this, holder, expected_gen]() {
            if (holder->empty()) return;
            if (hydrator_ && hydrator_->current_generation() != expected_gen) return;
            const auto &m = holder->front();
            if (batch_ && override_tags_ && (!m.artist.isEmpty() || !m.album.isEmpty() || !m.year.isEmpty())) {
                override_tags_->setChecked(true);
            }
            if (hydrator_) {
                if (hydrated_.generation_id != expected_gen) {
                    hydrated_ = HydratedTrackMeta{};
                    hydrated_.generation_id = expected_gen;
                }
                hydrator_->merge_online(hydrated_, m, m.art_bytes, expected_gen);
                setTextIfCleanAndUnfocused(artist_edit_, hydrated_.artist.value, &artist_user_dirty_);
                setTextIfCleanAndUnfocused(album_edit_, hydrated_.album.value, &album_user_dirty_);
                setTextIfCleanAndUnfocused(year_edit_, hydrated_.year.value, &year_user_dirty_);
                if (title_edit_) {
                    setTextIfCleanAndUnfocused(title_edit_, hydrated_.title.value, &title_user_dirty_);
                }
                if (!hydrated_.art.bytes.isEmpty() && manual_artwork_bytes_.isEmpty()) {
                    manual_artwork_bytes_ = hydrated_.art.bytes;
                    artwork_edit_->clear();
                    artwork_status_->setText(QStringLiteral("Online artwork loaded from %1 (%2 KB).")
                                                 .arg(m.source)
                                                 .arg(hydrated_.art.bytes.size() / 1024));
                }
            } else {
                if (artist_edit_->text().trimmed().isEmpty() && !m.artist.isEmpty()) {
                    setTextIfCleanAndUnfocused(artist_edit_, m.artist, &artist_user_dirty_);
                }
                if (album_edit_->text().trimmed().isEmpty() && !m.album.isEmpty()) {
                    setTextIfCleanAndUnfocused(album_edit_, m.album, &album_user_dirty_);
                }
                if (year_edit_->text().trimmed().isEmpty() && !m.year.isEmpty()) {
                    setTextIfCleanAndUnfocused(year_edit_, m.year, &year_user_dirty_);
                }
                if (title_edit_ && title_edit_->text().trimmed().isEmpty() && !m.title.isEmpty()) {
                    setTextIfCleanAndUnfocused(title_edit_, m.title, &title_user_dirty_);
                }
                if (!m.art_bytes.isEmpty()) {
                    manual_artwork_bytes_ = m.art_bytes;
                    artwork_edit_->clear();
                    artwork_status_->setText(QStringLiteral("Online artwork loaded from %1 (%2 KB).").arg(m.source).arg(m.art_bytes.size() / 1024));
                }
            }
            emit media_->status(QStringLiteral("Populated missing metadata from %1.").arg(m.source));
        }
    );
}

void ConversionPage::apply_manual_metadata(const OnlineMetadataCandidate &cand, const QByteArray &artwork) {
    OnlineMetadataCandidate applied = cand;
    if (hydrator_) {
        const uint64_t gen = hydrator_->begin_session();
        hydrated_ = HydratedTrackMeta{};
        hydrated_.generation_id = gen;
        hydrator_->merge_online(hydrated_, cand, artwork, gen);
        hydrator_->mark_user_edited(
            hydrated_,
            !cand.title.isEmpty(),
            !cand.artist.isEmpty(),
            !cand.album.isEmpty(),
            !cand.year.isEmpty(),
            !artwork.isEmpty()
        );
        applied.title = hydrated_.title.value;
        applied.artist = hydrated_.artist.value;
        applied.album = hydrated_.album.value;
        applied.year = hydrated_.year.value;
        if (!hydrated_.art.bytes.isEmpty()) {
            applied.art_bytes = hydrated_.art.bytes;
        }
    }
    if (batch_) {
        if (override_tags_) override_tags_->setChecked(true);
        artist_edit_->setText(applied.artist);
        album_edit_->setText(applied.album);
        year_edit_->setText(applied.year);
        artist_user_dirty_ = false;
        album_user_dirty_ = false;
        year_user_dirty_ = false;
    } else {
        if (title_edit_ && !applied.title.isEmpty()) title_edit_->setText(applied.title);
        if (!applied.artist.isEmpty()) artist_edit_->setText(applied.artist);
        if (!applied.album.isEmpty()) album_edit_->setText(applied.album);
        if (!applied.year.isEmpty()) year_edit_->setText(applied.year);
        title_user_dirty_ = false;
        artist_user_dirty_ = false;
        album_user_dirty_ = false;
        year_user_dirty_ = false;
    }
    const QByteArray art = !applied.art_bytes.isEmpty() ? applied.art_bytes : artwork;
    if (!art.isEmpty()) {
        manual_artwork_bytes_ = art;
        artwork_edit_->clear();
        artwork_status_->setText(QStringLiteral("Applied manual search artwork from %1 (%2 KB).").arg(cand.source).arg(art.size() / 1024));
    }
    emit media_->status(QStringLiteral("Applied manual metadata from %1.").arg(cand.source));
}

void ConversionPage::start_encode() {
    const QString src = source_->text().trimmed();
    const QString dst = output_->text().trimmed();
    if (src.isEmpty() || dst.isEmpty()) {
        emit media_->job_failed(QStringLiteral("Select both source and output paths before converting."));
        return;
    }

    const QString backend_id = selected_encoder_backend();
    const QString eff_profile = resolve_effective_encoder_profile(backend_id, profile_->currentText());
    const bool want_art = !embed_art_ || embed_art_->isChecked();
    QSettings *eff_settings = active_studio_settings();
    const bool sidecar_on = eff_settings
        ? eff_settings->value(QStringLiteral("conversion/sidecar_cover_art"), false).toBool()
        : QSettings().value(QStringLiteral("conversion/sidecar_cover_art"), false).toBool();
    const bool want_override = !batch_ || (override_tags_ && override_tags_->isChecked());
    const bool want_online_missing = batch_ && online_missing_ && online_missing_->isChecked();
    const bool rec = batch_ && recursive_ && recursive_->isChecked();
    const bool want_autoload = batch_ && autoload_ && autoload_->isChecked();

    const QString ov_title = title_edit_ ? title_edit_->text().trimmed() : QString();
    const QString ov_artist = artist_edit_->text().trimmed();
    const QString ov_album = album_edit_->text().trimmed();
    const QString ov_year = year_edit_->text().trimmed();

    if (batch_ && want_override && ov_artist.isEmpty() && ov_album.isEmpty() && ov_year.isEmpty()) {
        emit media_->job_failed(QStringLiteral("Enter at least one batch tag override or disable the override setting."));
        return;
    }

    QByteArray chosen_art = manual_artwork_bytes_;
    if (!artwork_edit_->text().trimmed().isEmpty()) {
        QFile af(artwork_edit_->text().trimmed());
        if (!af.open(QIODevice::ReadOnly)) {
            emit media_->job_failed(QStringLiteral("Cannot read selected artwork file: %1").arg(artwork_edit_->text()));
            return;
        }
        chosen_art = af.readAll();
    }

    auto outputs_created = std::make_shared<QStringList>();
    auto summary_msg = std::make_shared<QString>();

    if (!batch_) {
        if (QFileInfo::exists(dst)) {
            emit media_->job_failed(QStringLiteral("Output already exists (existing files are never overwritten): %1").arg(dst));
            return;
        }
        media_->run_job(
            QStringLiteral("Task"),
            [=](CancellationToken &cancel, const std::function<void(const QString &)> &progress, QString &err_out) {
                TrackMetadataInfo base = inspect_audio_tags_and_art(src);
                if (!ov_title.isEmpty()) base.tags[QStringLiteral("title")] = ov_title;
                if (!ov_artist.isEmpty()) base.tags[QStringLiteral("artist")] = ov_artist;
                if (!ov_album.isEmpty()) base.tags[QStringLiteral("album")] = ov_album;
                if (!ov_year.isEmpty()) base.tags[QStringLiteral("year")] = ov_year;

                const QByteArray art =
                    (want_art || sidecar_on) ? (!chosen_art.isEmpty() ? chosen_art : base.art_bytes) : QByteArray();
                QByteArray art_file_u8;
                QString sidecar_name;
                if (sidecar_on && !art.isEmpty()) {
                    QString sc_err;
                    const QString out_dir = QFileInfo(dst).absolutePath();
                    sidecar_name = write_sidecar_7zart(out_dir, art, ov_album.isEmpty() ? base.tags.value(QStringLiteral("album")) : ov_album, &sc_err);
                    if (sidecar_name.isEmpty()) {
                        err_out = sc_err.isEmpty() ? QStringLiteral("Failed to write cover.7zart") : sc_err;
                        return;
                    }
                    art_file_u8 = sidecar_name.toUtf8();
                }
                const QByteArray tjson = build_tags_json(base.tags);
                const QByteArray bid_u8 = backend_id.toUtf8();
                const QByteArray prof_u8 = eff_profile.toUtf8();
                const QByteArray src_u8 = QFileInfo(src).absoluteFilePath().toUtf8();
                const QByteArray dst_u8 = QFileInfo(dst).absoluteFilePath().toUtf8();

                auto c_prog = [](const char *msg, void *ud) {
                    auto *fn = static_cast<const std::function<void(const QString &)> *>(ud);
                    if (fn && msg) (*fn)(QString::fromUtf8(msg));
                };

                zlaf_encode_options_t opts{};
                opts.backend = bid_u8.constData();
                opts.classic_profile = prof_u8.constData();
                opts.tags_json = tjson.constData();
                if (!art.isEmpty()) {
                    opts.artwork_data = reinterpret_cast<const uint8_t *>(art.constData());
                    opts.artwork_len = static_cast<size_t>(art.size());
                }
                if (!art_file_u8.isEmpty()) {
                    opts.art_file = art_file_u8.constData();
                }
                opts.cancel_flag = &cancel.c_flag;
                opts.progress_cb = c_prog;
                opts.progress_user_data = const_cast<void *>(static_cast<const void *>(&progress));
                opts.source_path = src_u8.constData();
                attach_encoder_log_events(opts, media_);

                zlaf_encode_stats_t stats{};
                char cerr[512]{};
                const int rc = zlaf_convert_any_audio_to_v5_file(src_u8.constData(), dst_u8.constData(), 0, &opts, &stats, cerr, sizeof(cerr));
                if (rc != ZLAF_OK) {
                    if (!cancel.is_cancelled()) {
                        err_out = cerr[0] ? QString::fromUtf8(cerr) : QString::fromUtf8(zlaf_status_message(rc));
                    }
                    return;
                }
                outputs_created->push_back(QFileInfo(dst).absoluteFilePath());
                *summary_msg = QStringLiteral("Encoded & SHA-256 verified %1 (-%2%, %3 workers, %4s).")
                                   .arg(QFileInfo(dst).fileName())
                                   .arg(stats.savings_pct, 0, 'f', 1)
                                   .arg(stats.budget.effective_workers)
                                   .arg(stats.elapsed_sec, 0, 'f', 2);
            },
            [this, summary_msg]() {
                emit media_->status(*summary_msg);
            }
        );
        return;
    }

    /* Batch folder conversion */
    const QFileInfo src_fi(src);
    const QFileInfo dst_fi(dst);
    if (!src_fi.exists() || !src_fi.isDir()) {
        emit media_->job_failed(QStringLiteral("Source folder not found: %1").arg(src));
        return;
    }
    const QString src_abs = QDir::cleanPath(src_fi.absoluteFilePath());
    const QString dst_abs = QDir::cleanPath(dst_fi.absoluteFilePath());
    if (dst_abs.compare(src_abs, Qt::CaseInsensitive) == 0 ||
        dst_abs.startsWith(src_abs + QLatin1Char('/'), Qt::CaseInsensitive)) {
        emit media_->job_failed(QStringLiteral("Choose an output folder outside the source folder."));
        return;
    }

    media_->run_job(
        QStringLiteral("Task"),
        [=](CancellationToken &cancel, const std::function<void(const QString &)> &progress, QString &err_out) {
            QStringList files;
            QDirIterator it(
                src_abs,
                QDir::Files | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                rec ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags
            );
            while (it.hasNext()) {
                const QString p = it.next();
                if (is_supported_audio_extension(p) && !p.endsWith(QStringLiteral(".7zlaf"), Qt::CaseInsensitive)) {
                    files.push_back(p);
                }
            }
            files.sort(Qt::CaseInsensitive);
            if (files.isEmpty()) {
                err_out = QStringLiteral("No convertible audio files found.");
                return;
            }

            QDir base_dir(src_abs);
            QDir out_root(dst_abs);
            QSet<QString> seen_outputs;
            for (const QString &in_file : files) {
                const QFileInfo rel_fi(base_dir.relativeFilePath(in_file));
                const QString rel_dir = rel_fi.path();
                const QString out_sub = (rel_dir == QStringLiteral(".")) ? dst_abs : out_root.filePath(rel_dir);
                const QString out_file = QDir::cleanPath(QDir(out_sub).filePath(rel_fi.completeBaseName() + QStringLiteral(".7ZLAF")));
                const QString norm_out = out_file.toCaseFolded();
                if (seen_outputs.contains(norm_out)) {
                    err_out = QStringLiteral("Source filenames would produce duplicate output names. Rename them before converting.");
                    return;
                }
                seen_outputs.insert(norm_out);
            }

            int skipped = 0;
            const QByteArray bid_u8 = backend_id.toUtf8();
            const QByteArray prof_u8 = eff_profile.toUtf8();

            auto norm_fold = [](const QString &s) -> QString {
                return s.simplified().toCaseFolded();
            };

            for (int i = 0; i < files.size(); ++i) {
                if (cancel.is_cancelled()) return;
                const QString in_file = files[i];
                const QString file_name = QFileInfo(in_file).fileName();
                const QString rel = base_dir.relativeFilePath(in_file);
                const QFileInfo rel_fi(rel);
                const QString rel_dir = rel_fi.path();
                const QString out_sub = (rel_dir == QStringLiteral(".")) ? dst_abs : out_root.filePath(rel_dir);
                const QString out_file = QDir(out_sub).filePath(rel_fi.completeBaseName() + QStringLiteral(".7ZLAF"));

                if (QFileInfo::exists(out_file)) {
                    ++skipped;
                    progress(QStringLiteral("Skipping existing output: %1").arg(QFileInfo(out_file).fileName()));
                    continue;
                }

                progress(QStringLiteral("File %1/%2: %3").arg(i + 1).arg(files.size()).arg(file_name));
                const QByteArray in_u8 = QFileInfo(in_file).absoluteFilePath().toUtf8();
                TrackMetadataInfo tinfo = inspect_audio_tags_and_art(in_file);

                /* Check actual embedded title tag separately from filename-stem fallback for online_missing */
                QString embedded_title;
                {
                    zlaf_media_tags_t raw_mt{};
                    if (zlaf_read_media_tags(in_u8.constData(), &raw_mt) == ZLAF_OK) {
                        if (raw_mt.title[0]) {
                            embedded_title = QString::fromUtf8(raw_mt.title).trimmed();
                        }
                        zlaf_free_media_tags(&raw_mt);
                    }
                }

                if (want_override) {
                    if (!ov_artist.isEmpty()) tinfo.tags[QStringLiteral("artist")] = ov_artist;
                    if (!ov_album.isEmpty()) tinfo.tags[QStringLiteral("album")] = ov_album;
                    if (!ov_year.isEmpty()) tinfo.tags[QStringLiteral("year")] = ov_year;
                }
                QByteArray art = want_art ? (!chosen_art.isEmpty() ? chosen_art : tinfo.art_bytes) : QByteArray();

                if (want_online_missing) {
                    const bool miss_artist = tinfo.tags.value(QStringLiteral("artist")).trimmed().isEmpty();
                    const bool miss_album = tinfo.tags.value(QStringLiteral("album")).trimmed().isEmpty();
                    const bool miss_year = tinfo.tags.value(QStringLiteral("year")).trimmed().isEmpty();
                    const bool need_art = want_art && art.isEmpty();

                    if (miss_artist || miss_album || miss_year || need_art) {
                        const QString req_title = embedded_title;
                        const QString req_artist = tinfo.tags.value(QStringLiteral("artist")).trimmed();
                        if (req_title.isEmpty() || req_artist.isEmpty()) {
                            err_out = QStringLiteral(
                                "Online lookup for %1 requires both an existing title and artist; add tags or disable automatic lookup."
                            ).arg(file_name);
                            return;
                        }
                        if (cancel.is_cancelled()) return;

                        progress(QStringLiteral("Searching iTunes for %1 - %2...").arg(req_artist, req_title));
                        OnlineMetadataSearchHints hints;
                        hints.title = req_title;
                        hints.artist = req_artist;
                        hints.album = tinfo.tags.value(QStringLiteral("album")).trimmed();
                        if (tinfo.duration_sec > 0.0) {
                            hints.duration_ms = static_cast<int32_t>(
                                std::min<double>(tinfo.duration_sec * 1000.0, static_cast<double>(INT32_MAX)));
                        }
                        const auto hits = search_online_metadata(
                            req_artist + QLatin1Char(' ') + req_title,
                            QStringLiteral("single"),
                            QStringLiteral("itunes"),
                            nullptr,
                            cancel,
                            progress,
                            &hints
                        );
                        if (cancel.is_cancelled()) return;

                        const QString want_t = norm_fold(req_title);
                        const QString want_a = norm_fold(req_artist);
                        const QString have_alb = norm_fold(tinfo.tags.value(QStringLiteral("album")));

                        std::vector<OnlineMetadataCandidate> matches;
                        QSet<QString> distinct_album_years;
                        for (const auto &hit : hits) {
                            if (norm_fold(hit.title) == want_t &&
                                norm_fold(hit.artist) == want_a &&
                                (have_alb.isEmpty() || norm_fold(hit.album) == have_alb)) {
                                matches.push_back(hit);
                                distinct_album_years.insert(norm_fold(hit.album) + QLatin1Char('\x1F') + hit.year.trimmed());
                            }
                        }

                        if (matches.empty()) {
                            err_out = QStringLiteral("No exact online match for %1; no output was published for this track.").arg(file_name);
                            return;
                        }
                        if (distinct_album_years.size() != 1) {
                            err_out = QStringLiteral("Online matches for %1 have ambiguous albums or years; no output was published for this track.").arg(file_name);
                            return;
                        }

                        const auto &match = matches.front();
                        if (miss_artist && !match.artist.trimmed().isEmpty()) {
                            tinfo.tags[QStringLiteral("artist")] = match.artist.trimmed();
                        }
                        if (miss_album && !match.album.trimmed().isEmpty()) {
                            tinfo.tags[QStringLiteral("album")] = match.album.trimmed();
                        }
                        if (miss_year && !match.year.trimmed().isEmpty()) {
                            tinfo.tags[QStringLiteral("year")] = match.year.trimmed();
                        }

                        if (need_art && !match.art_urls.isEmpty()) {
                            progress(QStringLiteral("Downloading artwork for %1...").arg(file_name));
                            art = download_first_available_artwork(match.art_urls, cancel);
                            if (cancel.is_cancelled()) return;
                            if (art.isEmpty()) {
                                err_out = QStringLiteral("Artwork download failed for %1; no output was published for this track.").arg(file_name);
                                return;
                            }
                            if (QImage::fromData(art).isNull()) {
                                err_out = QStringLiteral("Downloaded artwork for %1 is invalid; no output was published for this track.").arg(file_name);
                                return;
                            }
                        }

                        if (tinfo.tags.value(QStringLiteral("artist")).trimmed().isEmpty() ||
                            tinfo.tags.value(QStringLiteral("album")).trimmed().isEmpty() ||
                            tinfo.tags.value(QStringLiteral("year")).trimmed().isEmpty() ||
                            (need_art && art.isEmpty())) {
                            err_out = QStringLiteral(
                                "Online match for %1 did not provide all requested missing tags or artwork; no output was published for this track."
                            ).arg(file_name);
                            return;
                        }
                    }
                }

                QDir().mkpath(out_sub);
                if (sidecar_on && art.isEmpty() && want_art) {
                    /* keep empty */
                }
                QByteArray batch_art = art;
                if (sidecar_on && batch_art.isEmpty()) {
                    batch_art = tinfo.art_bytes;
                }
                QByteArray art_file_u8;
                if (sidecar_on && !batch_art.isEmpty()) {
                    QString sc_err;
                    const QString sc_name = write_sidecar_7zart(
                        out_sub,
                        batch_art,
                        tinfo.tags.value(QStringLiteral("album")),
                        &sc_err
                    );
                    if (sc_name.isEmpty()) {
                        err_out = sc_err.isEmpty() ? QStringLiteral("Failed to write cover.7zart") : sc_err;
                        return;
                    }
                    art_file_u8 = sc_name.toUtf8();
                }
                const QByteArray tjson = build_tags_json(tinfo.tags);
                const QByteArray out_u8 = out_file.toUtf8();

                zlaf_encode_options_t opts{};
                opts.backend = bid_u8.constData();
                opts.classic_profile = prof_u8.constData();
                opts.tags_json = tjson.constData();
                if (!batch_art.isEmpty() && (want_art || sidecar_on)) {
                    opts.artwork_data = reinterpret_cast<const uint8_t *>(batch_art.constData());
                    opts.artwork_len = static_cast<size_t>(batch_art.size());
                }
                if (!art_file_u8.isEmpty()) {
                    opts.art_file = art_file_u8.constData();
                }
                opts.cancel_flag = &cancel.c_flag;
                attach_encoder_log_events(opts, media_);

                zlaf_encode_stats_t stats{};
                char cerr[512]{};
                const int rc = zlaf_convert_any_audio_to_v5_file(in_u8.constData(), out_u8.constData(), 0, &opts, &stats, cerr, sizeof(cerr));
                if (rc != ZLAF_OK) {
                    if (!cancel.is_cancelled()) {
                        err_out = QStringLiteral("%1: %2").arg(file_name, cerr[0] ? QString::fromUtf8(cerr) : QString::fromUtf8(zlaf_status_message(rc)));
                    }
                    return;
                }
                outputs_created->push_back(out_file);
            }
            *summary_msg = QStringLiteral("Converted %1 files; skipped %2 existing outputs.").arg(outputs_created->size()).arg(skipped);
        },
        [this, want_autoload, outputs_created, summary_msg]() {
            if (want_autoload && add_files_to_queue_ && !outputs_created->isEmpty()) {
                add_files_to_queue_(*outputs_created);
            }
            emit media_->status(*summary_msg);
        }
    );
}

/* ================= MetadataPage (.7ZLAF v5 Non-Destructive Copy) ================= */

void MetadataPage::refresh_encoder_version_labels(const QString &backend_id) {
    const QString gen = encoder_generation_ui_label(backend_id);
    const QString container = encoder_container_ui_label(backend_id);
    if (editor_title_) {
        editor_title_->setText(QStringLiteral("Metadata editor (%1 container; Settings encoder %2)")
                                   .arg(container, gen));
    }
    if (save_button_) {
        save_button_->setToolTip(
            QStringLiteral("Write a verified new %1 copy. Loaded-file encoder provenance badges stay file-backed.")
                .arg(container)
        );
    }
}


MetadataPage::MetadataPage(
    MediaController *media,
    QCheckBox *apply_tags,
    QCheckBox *apply_art,
    QWidget *parent
) : QWidget(parent), media_(media), apply_tags_(apply_tags), apply_art_(apply_art) {
    auto *layout = new QVBoxLayout(this);
    editor_title_ = new QLabel(QStringLiteral("Metadata editor"));
    editor_title_->setObjectName(QStringLiteral("title"));
    layout->addWidget(editor_title_);

    auto *notice = new QLabel(QStringLiteral(
        "Writes a verified new file; the source is never modified. Enable tags or artwork in Settings -> Metadata. Empty tag fields remove those tags."
    ));
    notice->setWordWrap(true);
    layout->addWidget(notice);

    auto *form = new QFormLayout();
    source_ = add_path_field(form, QStringLiteral("Source .7ZLAF file"), [this]() { browse_source(); });
    output_ = add_path_field(form, QStringLiteral("New .7ZLAF file"), [this]() { browse_output(); }, false);
    title_ = new QLineEdit();
    artist_ = new QLineEdit();
    album_ = new QLineEdit();
    year_ = new QLineEdit();
    provenance_ = new QLabel(QStringLiteral("Not loaded"));
    provenance_->setObjectName(QStringLiteral("metadataProvenance"));
    provenance_->setWordWrap(true);
    form->addRow(QStringLiteral("Title"), title_);
    form->addRow(QStringLiteral("Artist"), artist_);
    form->addRow(QStringLiteral("Album"), album_);
    form->addRow(QStringLiteral("Year"), year_);
    form->addRow(QStringLiteral("Encoder provenance"), provenance_);
    artwork_ = add_path_field(form, QStringLiteral("Replacement artwork (optional)"), [this]() { browse_artwork(); });
    layout->addLayout(form);

    remove_art_ = new QCheckBox(QStringLiteral("Remove embedded artwork"));
    layout->addWidget(remove_art_);

    art_status_ = new QLabel(QStringLiteral("Load a v5 file to inspect its embedded artwork."));
    art_status_->setWordWrap(true);
    layout->addWidget(art_status_);

    save_button_ = new QPushButton(QStringLiteral("Save edited copy"));
    connect(save_button_, &QPushButton::clicked, this, &MetadataPage::save_copy);
    layout->addWidget(save_button_);

    cancel_button_ = new QPushButton(QStringLiteral("Cancel operation"));
    cancel_button_->setEnabled(false);
    connect(cancel_button_, &QPushButton::clicked, media_, &MediaController::cancel_jobs);
    layout->addWidget(cancel_button_);
    layout->addStretch();

    connect(media_, &MediaController::changed, this, &MetadataPage::update_buttons);
    update_buttons();
}

void MetadataPage::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    update_buttons();
}

void MetadataPage::update_buttons() {
    if (!isVisible()) return;
    const bool busy = media_->has_job(QStringLiteral("Task"));
    setEnabledIfChanged(save_button_, !busy);
    setEnabledIfChanged(cancel_button_, busy);
}

void MetadataPage::browse_source() {
    const QString container = encoder_container_ui_label(QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD));
    const QString f = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Open %1 file").arg(container),
        default_music_folder(),
        QStringLiteral("7ZLAF files (*.7ZLAF *.7zlaf)")
    );
    if (!f.isEmpty()) load_source(f);
}

void MetadataPage::load_source(const QString &path) {
    const QFileInfo fi(path);
    if (!fi.exists()) return;
    source_->setText(QDir::toNativeSeparators(fi.absoluteFilePath()));
    const QDir meta_out_dir = has_configured_default_output_folder() ? QDir(default_output_folder()) : fi.dir();
    output_->setText(QDir::toNativeSeparators(meta_out_dir.filePath(fi.completeBaseName() + QStringLiteral(" (edited).7ZLAF"))));
    artwork_->clear();
    remove_art_->setChecked(false);

    const QByteArray u8 = fi.absoluteFilePath().toUtf8();
    zlaf_probe_info_t probe{};
    if (zlaf_probe_file(u8.constData(), 1, &probe) != ZLAF_OK || probe.version != 5) {
        zlaf_free_probe_info(&probe);
        emit media_->job_failed(QStringLiteral("Metadata editing supports valid %1 files only.")
                                    .arg(encoder_container_ui_label(QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD))));
        return;
    }

    QMap<QString, QString> tmap;
    if (probe.tags_json && probe.tags_json_len > 0) {
        const QJsonDocument doc = QJsonDocument::fromJson(QByteArray(probe.tags_json, static_cast<qsizetype>(probe.tags_json_len)));
        if (doc.isObject()) {
            const QJsonObject obj = doc.object();
            for (auto it = obj.begin(); it != obj.end(); ++it) {
                tmap[it.key()] = it.value().toString();
            }
        }
    }
    title_->setText(tmap.value(QStringLiteral("title")));
    artist_->setText(tmap.value(QStringLiteral("artist")));
    album_->setText(tmap.value(QStringLiteral("album")));
    year_->setText(tmap.value(QStringLiteral("year")));

    QString gen = QString::fromUtf8(probe.encoder_generation).trimmed();
    QString backend = QString::fromUtf8(probe.encoder_backend).trimmed();
    QString mode = QString::fromUtf8(probe.encoder_mode).trimmed();
    if (gen.isEmpty()) gen = tmap.value(QStringLiteral("encoder_generation")).trimmed();
    if (backend.isEmpty()) backend = tmap.value(QStringLiteral("encoder_backend")).trimmed();
    if (mode.isEmpty()) mode = tmap.value(QStringLiteral("encoder_mode")).trimmed();
    if (!gen.isEmpty() || !backend.isEmpty() || !mode.isEmpty()) {
        QStringList parts;
        if (!gen.isEmpty()) parts << gen;
        if (!mode.isEmpty()) parts << mode;
        else if (!backend.isEmpty()) parts << backend;
        provenance_->setText(parts.join(QStringLiteral(" · ")) + QStringLiteral(" (read-only; preserved on save)"));
    } else {
        provenance_->setText(QStringLiteral("Unmarked / classic container (no V6 encoder_generation tags)"));
    }

    if (probe.artwork_len > 0) {
        art_status_->setText(QStringLiteral("Embedded artwork found (%1 bytes, %2) and kept unless replaced or removed.")
                                 .arg(probe.artwork_len)
                                 .arg(QString::fromUtf8(probe.artwork_mime[0] ? probe.artwork_mime : "image")));
    } else {
        art_status_->setText(QStringLiteral("No embedded artwork found in source %1 file.")
                                 .arg(encoder_container_ui_label(QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD))));
    }
    zlaf_free_probe_info(&probe);
    emit media_->status(QStringLiteral("Loaded metadata from %1.").arg(fi.fileName()));
}

void MetadataPage::browse_output() {
    const QString container = encoder_container_ui_label(QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD));
    const QString f = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Save edited %1 copy").arg(container),
        output_->text().trimmed().isEmpty() ? default_output_folder() : output_->text().trimmed(),
        QStringLiteral("7ZLAF files (*.7ZLAF *.7zlaf)")
    );
    if (!f.isEmpty()) output_->setText(QDir::toNativeSeparators(f));
}

void MetadataPage::browse_artwork() {
    const QString f = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Choose replacement artwork"),
        default_music_folder(),
        QStringLiteral("Images (*.jpg *.jpeg *.png *.webp *.gif *.bmp);;All files (*)")
    );
    if (!f.isEmpty()) {
        artwork_->setText(QDir::toNativeSeparators(f));
        remove_art_->setChecked(false);
    }
}

void MetadataPage::save_copy() {
    const QString src = source_->text().trimmed();
    const QString dst = output_->text().trimmed();
    if (src.isEmpty() || dst.isEmpty()) {
        emit media_->job_failed(QStringLiteral("Select both source and new output .7ZLAF files."));
        return;
    }
    const QFileInfo sfi(src);
    const QFileInfo dfi(dst);
    if (sfi.absoluteFilePath().compare(dfi.absoluteFilePath(), Qt::CaseInsensitive) == 0) {
        emit media_->job_failed(QStringLiteral("Choose a new output file; the source cannot be overwritten."));
        return;
    }
    if (dfi.exists()) {
        emit media_->job_failed(QStringLiteral("Output already exists: %1").arg(dst));
        return;
    }
    if (dfi.suffix().compare(QStringLiteral("7zlaf"), Qt::CaseInsensitive) != 0) {
        emit media_->job_failed(QStringLiteral("The output file must have a .7ZLAF extension."));
        return;
    }
    const bool do_tags = !apply_tags_ || apply_tags_->isChecked();
    const bool do_art = !apply_art_ || apply_art_->isChecked();
    if (!do_tags && !do_art) {
        emit media_->job_failed(QStringLiteral("Enable Apply metadata tags or Apply album art in Settings."));
        return;
    }

    QMap<QString, QString> new_tags;
    new_tags[QStringLiteral("title")] = title_->text().trimmed();
    new_tags[QStringLiteral("artist")] = artist_->text().trimmed();
    new_tags[QStringLiteral("album")] = album_->text().trimmed();
    new_tags[QStringLiteral("year")] = year_->text().trimmed();

    const bool rem_art = do_art && remove_art_->isChecked();
    const QString art_path = (do_art && !rem_art) ? artwork_->text().trimmed() : QString();

    media_->run_job(
        QStringLiteral("Task"),
        [=](CancellationToken &, const std::function<void(const QString &)> &progress, QString &err_out) {
            progress(QStringLiteral("Updating metadata and verifying encoded audio payload is unchanged..."));
            const QByteArray src_u8 = sfi.absoluteFilePath().toUtf8();
            const QByteArray dst_u8 = dfi.absoluteFilePath().toUtf8();

            QByteArray tjson;
            if (do_tags) {
                /* Read existing non-core keys so only edited empty fields are removed while V6 provenance is preserved */
                zlaf_probe_info_t p{};
                QJsonObject merged;
                if (zlaf_probe_file(src_u8.constData(), 0, &p) == ZLAF_OK && p.tags_json && p.tags_json_len > 0) {
                    const QJsonDocument d = QJsonDocument::fromJson(QByteArray(p.tags_json, static_cast<qsizetype>(p.tags_json_len)));
                    if (d.isObject()) merged = d.object();
                }
                zlaf_free_probe_info(&p);
                for (auto it = new_tags.begin(); it != new_tags.end(); ++it) {
                    if (it.value().isEmpty()) merged.remove(it.key());
                    else merged.insert(it.key(), it.value());
                }
                tjson = QJsonDocument(merged).toJson(QJsonDocument::Compact);
            }

            QByteArray art_bytes;
            if (!art_path.isEmpty()) {
                QFile af(art_path);
                if (!af.open(QIODevice::ReadOnly)) {
                    err_out = QStringLiteral("Cannot open replacement artwork: %1").arg(art_path);
                    return;
                }
                art_bytes = af.readAll();
                if (QImage::fromData(art_bytes).isNull()) {
                    err_out = QStringLiteral("Replacement artwork is not a valid decodable image.");
                    return;
                }
            }

            const int rc = zlaf_update_v5_metadata_file(
                src_u8.constData(),
                dst_u8.constData(),
                0 /* never overwrite */,
                do_tags ? tjson.constData() : nullptr,
                !art_bytes.isEmpty() ? reinterpret_cast<const uint8_t *>(art_bytes.constData()) : nullptr,
                static_cast<size_t>(art_bytes.size()),
                rem_art ? 1 : 0
            );
            if (rc != ZLAF_OK) {
                err_out = QStringLiteral("Metadata save failed: %1").arg(QString::fromUtf8(zlaf_status_message(rc)));
            }
        },
        [this, dfi]() {
            emit media_->status(QStringLiteral("Saved verified %1 copy: %2")
                                    .arg(encoder_container_ui_label(QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD)), dfi.fileName()));
        }
    );
}

/* ================= EncoderBenchmarkPanel (Settings > Conversion) ================= */

EncoderBenchmarkPanel::EncoderBenchmarkPanel(
    MediaController *media,
    std::function<QString()> get_backend_fn,
    std::function<QString()> get_profile_fn,
    QWidget *parent
) : QWidget(parent),
    media_(media),
    get_backend_fn_(std::move(get_backend_fn)),
    get_profile_fn_(std::move(get_profile_fn)) {

    setObjectName(QStringLiteral("encoderBenchmarkPanel"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 8, 0, 0);
    layout->setSpacing(6);

    auto *heading = new QLabel(QStringLiteral("Encoder benchmark"));
    heading->setObjectName(QStringLiteral("sectionTitle"));
    layout->addWidget(heading);

    desc_label_ = new QLabel();
    desc_label_->setWordWrap(true);
    layout->addWidget(desc_label_);
    refresh_encoder_version_labels(
        get_backend_fn_ ? normalize_encoder_backend_id(get_backend_fn_()) : QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD)
    );

    auto *form = new QFormLayout();
    auto *src_row = new QHBoxLayout();
    audio_source_ = new QLineEdit();
    audio_source_->setObjectName(QStringLiteral("benchmarkAudioSource"));
    audio_source_->setReadOnly(true);
    audio_source_->setPlaceholderText(QStringLiteral("Built-in deterministic test signal (or choose an audio file)"));
    src_row->addWidget(audio_source_, 1);

    browse_audio_btn_ = new QPushButton(QStringLiteral("Browse..."));
    browse_audio_btn_->setObjectName(QStringLiteral("browseBenchmarkAudio"));
    connect(browse_audio_btn_, &QPushButton::clicked, this, &EncoderBenchmarkPanel::browse_audio);
    src_row->addWidget(browse_audio_btn_);

    clear_audio_btn_ = new QPushButton(QStringLiteral("Clear"));
    clear_audio_btn_->setObjectName(QStringLiteral("clearBenchmarkAudio"));
    connect(clear_audio_btn_, &QPushButton::clicked, audio_source_, &QLineEdit::clear);
    src_row->addWidget(clear_audio_btn_);
    form->addRow(QStringLiteral("Benchmark audio (optional)"), src_row);

    auto *out_row = new QHBoxLayout();
    output_dir_ = new QLineEdit();
    output_dir_->setObjectName(QStringLiteral("benchmarkOutputDir"));
    output_dir_->setReadOnly(true);
    QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (docs.isEmpty()) docs = QDir::homePath();
    output_dir_->setText(QDir::toNativeSeparators(QDir(docs).filePath(QStringLiteral("7ZLAF Benchmarks"))));
    out_row->addWidget(output_dir_, 1);

    browse_dir_btn_ = new QPushButton(QStringLiteral("Browse..."));
    browse_dir_btn_->setObjectName(QStringLiteral("browseBenchmarkDir"));
    connect(browse_dir_btn_, &QPushButton::clicked, this, &EncoderBenchmarkPanel::browse_output_dir);
    out_row->addWidget(browse_dir_btn_);
    form->addRow(QStringLiteral("Save raw logs to"), out_row);
    layout->addLayout(form);

    auto *btn_row = new QHBoxLayout();
    run_btn_ = new QPushButton(QStringLiteral("Run encoder benchmark"));
    run_btn_->setObjectName(QStringLiteral("runEncoderBenchmark"));
    connect(run_btn_, &QPushButton::clicked, this, &EncoderBenchmarkPanel::run_benchmark);
    btn_row->addWidget(run_btn_);

    cancel_btn_ = new QPushButton(QStringLiteral("Cancel benchmark"));
    cancel_btn_->setObjectName(QStringLiteral("cancelEncoderBenchmark"));
    cancel_btn_->setEnabled(false);
    connect(cancel_btn_, &QPushButton::clicked, this, [this]() {
        media_->cancel_job(QStringLiteral("EncoderBenchmark"));
    });
    btn_row->addWidget(cancel_btn_);
    layout->addLayout(btn_row);

    status_label_ = new QLabel(QStringLiteral("Benchmark has not been run in this session."));
    status_label_->setObjectName(QStringLiteral("benchmarkStatus"));
    status_label_->setWordWrap(true);
    layout->addWidget(status_label_);

    report_view_ = new QPlainTextEdit();
    report_view_->setObjectName(QStringLiteral("benchmarkReport"));
    report_view_->setReadOnly(true);
    report_view_->setMinimumHeight(170);
    report_view_->setFont(QFont(QStringLiteral("Consolas"), 9));
    report_view_->setPlaceholderText(QStringLiteral("Raw benchmark log and 1-10 score breakdown will appear here."));
    layout->addWidget(report_view_);

    connect(media_, &MediaController::changed, this, &EncoderBenchmarkPanel::update_buttons);
    update_buttons();
}

void EncoderBenchmarkPanel::refresh_encoder_version_labels(const QString &backend_id) {
    const QString container = encoder_container_ui_label(backend_id);
    const QString gen = encoder_generation_ui_label(backend_id);
    if (!desc_label_) return;
    desc_label_->setText(QStringLiteral(
        "Measure real lossless %1 encode throughput, compression ratio and independent decode SHA-256 "
        "verification using the selected encoder backend above (%2 provenance). Produces a 1-10 score from reference speed/compression "
        "anchors and writes raw text + JSON logs locally (never uploaded)."
    ).arg(container, gen));
}

void EncoderBenchmarkPanel::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    update_buttons();
}

void EncoderBenchmarkPanel::update_buttons() {
    if (!isVisible()) return;
    const bool busy = media_->has_job(QStringLiteral("EncoderBenchmark")) || media_->has_job(QStringLiteral("Task"));
    setEnabledIfChanged(run_btn_, !busy);
    setEnabledIfChanged(browse_audio_btn_, !busy);
    setEnabledIfChanged(clear_audio_btn_, !busy);
    setEnabledIfChanged(browse_dir_btn_, !busy);
    setEnabledIfChanged(cancel_btn_, media_->has_job(QStringLiteral("EncoderBenchmark")));
}

void EncoderBenchmarkPanel::browse_audio() {
    QStringList pats;
    for (const QString &ext : supported_audio_extensions()) pats << (QLatin1Char('*') + ext);
    const QString f = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Select benchmark audio file"),
        default_music_folder(),
        QStringLiteral("Audio files (%1);;All files (*)").arg(pats.join(QLatin1Char(' ')))
    );
    if (!f.isEmpty()) audio_source_->setText(QDir::toNativeSeparators(f));
}

void EncoderBenchmarkPanel::browse_output_dir() {
    const QString d = QFileDialog::getExistingDirectory(this, QStringLiteral("Select benchmark log output folder"), output_dir_->text());
    if (!d.isEmpty()) output_dir_->setText(QDir::toNativeSeparators(d));
}

void EncoderBenchmarkPanel::run_benchmark() {
    const QString out_dir = output_dir_->text().trimmed();
    if (out_dir.isEmpty()) {
        emit media_->job_failed(QStringLiteral("Choose a folder to save raw benchmark logs."));
        return;
    }
    const QString src_path = audio_source_->text().trimmed();
    const QString backend_id = get_backend_fn_ ? normalize_encoder_backend_id(get_backend_fn_()) : QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD);
    const QString prof = get_profile_fn_ ? resolve_effective_encoder_profile(backend_id, get_profile_fn_()) : QStringLiteral("Fast");

    status_label_->setText(QStringLiteral("Running lossless encoder benchmark..."));
    auto res_holder = std::make_shared<zlaf_benchmark_result_t>();
    auto txt_path_out = std::make_shared<QString>();

    media_->run_job(
        QStringLiteral("EncoderBenchmark"),
        [=](CancellationToken &cancel, const std::function<void(const QString &)> &progress, QString &err_out) {
            QDir dir(out_dir);
            if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
                err_out = QStringLiteral("Cannot create benchmark output directory: %1").arg(out_dir);
                return;
            }

            auto c_prog = [](const char *msg, void *ud) {
                auto *fn = static_cast<const std::function<void(const QString &)> *>(ud);
                if (fn && msg) (*fn)(QString::fromUtf8(msg));
            };
            const QByteArray src_u8 = src_path.toUtf8();
            const QByteArray bid_u8 = backend_id.toUtf8();
            const QByteArray prof_u8 = prof.toUtf8();

            const int rc = zlaf_run_encoder_benchmark(
                src_u8.isEmpty() ? nullptr : src_u8.constData(),
                bid_u8.constData(),
                prof_u8.constData(),
                30.0,
                &cancel.c_flag,
                c_prog,
                const_cast<void *>(static_cast<const void *>(&progress)),
                res_holder.get()
            );
            if (rc != ZLAF_OK || !res_holder->passed) {
                if (!cancel.is_cancelled()) {
                    err_out = res_holder->error_message[0]
                                  ? QString::fromUtf8(res_holder->error_message)
                                  : QStringLiteral("Encoder benchmark failed (%1).").arg(QString::fromUtf8(zlaf_status_message(rc)));
                }
                return;
            }

            const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
            const QString txt_file = dir.filePath(QStringLiteral("7zlaf-benchmark-%1.txt").arg(stamp));
            const QString json_file = dir.filePath(QStringLiteral("7zlaf-benchmark-%1.json").arg(stamp));
            {
                QFile tf(txt_file);
                if (tf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    tf.write(res_holder->raw_log);
                }
            }
            {
                QJsonObject jobj;
                jobj.insert(QStringLiteral("app_version"), QString::fromUtf8(zlaf_version_string()));
                jobj.insert(QStringLiteral("passed"), static_cast<bool>(res_holder->passed));
                jobj.insert(QStringLiteral("score"), res_holder->score);
                jobj.insert(QStringLiteral("speed_subscore"), res_holder->speed_subscore);
                jobj.insert(QStringLiteral("compression_subscore"), res_holder->compression_subscore);
                jobj.insert(QStringLiteral("throughput_mib_s"), res_holder->throughput_mib_s);
                jobj.insert(QStringLiteral("realtime_factor"), res_holder->realtime_factor);
                jobj.insert(QStringLiteral("compression_ratio"), res_holder->compression_ratio);
                jobj.insert(QStringLiteral("space_savings_pct"), res_holder->space_savings_pct);
                jobj.insert(QStringLiteral("elapsed_sec"), res_holder->elapsed_sec);
                jobj.insert(QStringLiteral("lossless_verified"), static_cast<bool>(res_holder->lossless_verified));
                jobj.insert(QStringLiteral("pcm_sha256"), QString::fromUtf8(res_holder->pcm_sha256));
                jobj.insert(QStringLiteral("decoded_pcm_sha256"), QString::fromUtf8(res_holder->decoded_pcm_sha256));
                jobj.insert(QStringLiteral("backend_id"), QString::fromUtf8(res_holder->backend_id));
                jobj.insert(QStringLiteral("backend_label"), QString::fromUtf8(res_holder->backend_label));
                jobj.insert(QStringLiteral("effective_workers"), res_holder->budget.effective_workers);
                QFile jf(json_file);
                if (jf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    jf.write(QJsonDocument(jobj).toJson(QJsonDocument::Indented));
                }
            }
            *txt_path_out = txt_file;
        },
        [this, res_holder, txt_path_out]() {
            report_view_->setPlainText(QString::fromUtf8(res_holder->raw_log));
            const QString summary = QStringLiteral("Verified score: %1 / 10.00 (%2 MiB/s, %3x real-time, -%4% savings). Saved %5")
                                        .arg(res_holder->score, 0, 'f', 2)
                                        .arg(res_holder->throughput_mib_s, 0, 'f', 2)
                                        .arg(res_holder->realtime_factor, 0, 'f', 1)
                                        .arg(res_holder->space_savings_pct, 0, 'f', 1)
                                        .arg(QFileInfo(*txt_path_out).fileName());
            status_label_->setText(summary);
            emit media_->status(summary);
        }
    );
}

} // namespace zlaf::qt
