#include "zlaf_qt_media.hpp"
#include "zlaf_qt_encoder_log.hpp"
#include "zlaf_qt_track_readout.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QPointer>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <climits>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#endif

namespace zlaf::qt {

namespace {

std::mutex g_optical_mutex;
QMap<QString, QString> g_optical_owners;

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
        int16_t s = static_cast<int16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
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
        int32_t v = static_cast<int32_t>(static_cast<uint32_t>(p[0]) |
                                         (static_cast<uint32_t>(p[1]) << 8) |
                                         (static_cast<uint32_t>(p[2]) << 16) |
                                         (static_cast<uint32_t>(p[3]) << 24));
        return static_cast<double>(v) / 2147483648.0;
    }
    int8_t s8 = static_cast<int8_t>(p[0]);
    return static_cast<double>(s8) / 128.0;
}

void write_pcm_norm(uint8_t *dst, uint16_t sw, double v) noexcept {
    const double cl = std::clamp(v, -1.0, 0.99999988);
    if (sw == 2) {
        int32_t q = std::clamp(static_cast<int32_t>(std::lround(cl * 32768.0)), -32768, 32767);
        uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(q));
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
    } else if (sw == 3) {
        int32_t q = std::clamp(static_cast<int32_t>(std::lround(cl * 8388608.0)), -8388608, 8388607);
        uint32_t u = static_cast<uint32_t>(q);
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        dst[2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
    } else if (sw == 4) {
        int64_t q = std::clamp<int64_t>(static_cast<int64_t>(std::llround(cl * 2147483648.0)), -2147483648LL, 2147483647LL);
        uint32_t u = static_cast<uint32_t>(static_cast<int32_t>(q));
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        dst[2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
        dst[3] = static_cast<uint8_t>((u >> 24) & 0xFFu);
    } else {
        int32_t q = std::clamp(static_cast<int32_t>(std::lround(cl * 128.0)), -128, 127);
        dst[0] = static_cast<uint8_t>(static_cast<int8_t>(q));
    }
}

QByteArray https_get_bytes(const QString &url, uint32_t timeout_ms, QString *err_out = nullptr) {
    uint8_t *body = nullptr;
    size_t len = 0;
    uint32_t st = 0;
    char err[512]{};
    const QByteArray u8 = url.toUtf8();
    const int rc = zlaf_https_get(u8.constData(), timeout_ms, &body, &len, &st, err, sizeof(err));
    if (rc != ZLAF_OK || st < 200 || st >= 300 || !body) {
        if (body) zlaf_free_buffer(body);
        if (err_out) {
            *err_out = err[0] ? QString::fromUtf8(err)
                              : QStringLiteral("HTTPS request failed (HTTP %1)").arg(st);
        }
        return {};
    }
    QByteArray out(reinterpret_cast<const char *>(body), static_cast<qsizetype>(len));
    zlaf_free_buffer(body);
    return out;
}

} // namespace

QString default_music_folder() {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (dir.isEmpty() || !QDir(dir).exists()) {
        dir = QDir::homePath();
    }
    return QDir::toNativeSeparators(dir);
}

namespace {
QSettings *g_active_studio_settings = nullptr;

bool is_valid_absolute_output_path(const QString &raw) {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty() || !QDir::isAbsolutePath(trimmed)) {
        return false;
    }
    static constexpr const char kBadChars[] = "<>|?*\"";
    for (char c : kBadChars) {
        if (c != '\0' && trimmed.contains(QLatin1Char(c))) {
            return false;
        }
    }
    return true;
}

#ifdef _WIN32
QString read_windows_installer_reg_string(const wchar_t *value_name) {
    wchar_t raw_buf[2048]{};
    DWORD cb = sizeof(raw_buf) - sizeof(wchar_t);
    DWORD reg_type = 0;
    const LSTATUS st = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\TenPandaBNM\\7ZLAFStudio",
        value_name,
        RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
        &reg_type,
        raw_buf,
        &cb
    );
    if (st != ERROR_SUCCESS || raw_buf[0] == L'\0') {
        return QString();
    }
    if (reg_type == REG_EXPAND_SZ) {
        wchar_t exp_buf[2048]{};
        const DWORD n = ExpandEnvironmentStringsW(raw_buf, exp_buf, 2048);
        if (n > 0 && n < 2048) {
            return QString::fromWCharArray(exp_buf).trimmed();
        }
    }
    return QString::fromWCharArray(raw_buf).trimmed();
}
#endif
} // namespace

QSettings *active_studio_settings() {
    return g_active_studio_settings;
}

void set_active_studio_settings(QSettings *settings) {
    g_active_studio_settings = settings;
}

bool has_configured_default_output_folder(QSettings *settings) {
    QSettings *eff = settings ? settings : g_active_studio_settings;
    if (eff) {
        const QString cfg = eff->value(QStringLiteral("setup/default_output_dir")).toString().trimmed();
        if (is_valid_absolute_output_path(cfg)) {
            return true;
        }
        /* When running against an isolated IniFormat QSettings (e.g. --self-test), do not read ambient HKCU registry. */
        if (eff->format() == QSettings::IniFormat) {
            return false;
        }
    }
#ifdef _WIN32
    const QString reg_out = read_windows_installer_reg_string(L"OutputDirectory");
    if (is_valid_absolute_output_path(reg_out)) {
        return true;
    }
#endif
    return false;
}

QString default_output_folder(QSettings *settings) {
    QSettings *eff = settings ? settings : g_active_studio_settings;
    if (eff) {
        const QString cfg = eff->value(QStringLiteral("setup/default_output_dir")).toString().trimmed();
        if (is_valid_absolute_output_path(cfg)) {
            return QDir::toNativeSeparators(QDir::cleanPath(cfg));
        }
        if (eff->format() == QSettings::IniFormat) {
            return default_music_folder();
        }
    }
#ifdef _WIN32
    const QString reg_out = read_windows_installer_reg_string(L"OutputDirectory");
    if (is_valid_absolute_output_path(reg_out)) {
        return QDir::toNativeSeparators(QDir::cleanPath(reg_out));
    }
#endif
    return default_music_folder();
}

void apply_windows_installer_initial_defaults(
    QSettings &settings,
    const QMap<QString, QString> &installer_values
) {
    bool changed = false;
    if (!settings.contains(QStringLiteral("setup/default_output_dir"))) {
        const QString out_dir = installer_values.value(QStringLiteral("OutputDirectory")).trimmed();
        if (is_valid_absolute_output_path(out_dir)) {
            settings.setValue(QStringLiteral("setup/default_output_dir"), QDir::cleanPath(out_dir));
            changed = true;
        }
    }
    if (!settings.contains(QStringLiteral("appearance/theme"))) {
        const QString theme = installer_values.value(QStringLiteral("DefaultColorTheme")).trimmed().toLower();
        if (theme == QStringLiteral("system") || theme == QStringLiteral("dark") || theme == QStringLiteral("light")) {
            settings.setValue(QStringLiteral("appearance/theme"), theme);
            changed = true;
        }
    }
    if (!settings.contains(QStringLiteral("conversion/encoder_backend"))) {
        const QString enc = installer_values.value(QStringLiteral("DefaultEncoderMode")).trimmed();
        if (!enc.isEmpty()) {
            bool invalid = false;
            const QString norm = normalize_encoder_backend_id(enc, &invalid);
            if (!invalid) {
                settings.setValue(QStringLiteral("conversion/encoder_backend"), norm);
                changed = true;
            }
        }
    }
    if (!settings.contains(QStringLiteral("placeholders/cd_auto_load_var"))) {
        const QString cd_auto = installer_values.value(QStringLiteral("DefaultCdAutoLoad")).trimmed();
        if (cd_auto == QStringLiteral("0") || cd_auto == QStringLiteral("1")) {
            settings.setValue(QStringLiteral("placeholders/cd_auto_load_var"), cd_auto == QStringLiteral("1"));
            changed = true;
        }
    }
    if (!settings.contains(QStringLiteral("cd/auto_online_metadata"))) {
        const QString online_art = installer_values.value(QStringLiteral("DefaultOnlineArt")).trimmed();
        if (online_art == QStringLiteral("0") || online_art == QStringLiteral("1")) {
            settings.setValue(QStringLiteral("cd/auto_online_metadata"), online_art == QStringLiteral("1"));
            changed = true;
        }
    }
    if (changed) {
        settings.sync();
    }
}

void apply_windows_installer_initial_defaults(QSettings &settings) {
#ifdef _WIN32
    QMap<QString, QString> vals;
    const auto put_if_set = [&vals](const QString &key, const wchar_t *reg_name) {
        const QString v = read_windows_installer_reg_string(reg_name);
        if (!v.isEmpty()) {
            vals.insert(key, v);
        }
    };
    put_if_set(QStringLiteral("OutputDirectory"), L"OutputDirectory");
    put_if_set(QStringLiteral("DefaultColorTheme"), L"DefaultColorTheme");
    put_if_set(QStringLiteral("DefaultEncoderMode"), L"DefaultEncoderMode");
    put_if_set(QStringLiteral("DefaultCdAutoLoad"), L"DefaultCdAutoLoad");
    put_if_set(QStringLiteral("DefaultOnlineArt"), L"DefaultOnlineArt");
    if (!vals.isEmpty()) {
        apply_windows_installer_initial_defaults(settings, vals);
    }
#else
    (void)settings;
#endif
}

QStringList supported_audio_extensions() {
    return {
        QStringLiteral(".7zlaf"), QStringLiteral(".wav"),  QStringLiteral(".wave"),
        QStringLiteral(".flac"),  QStringLiteral(".mp3"),  QStringLiteral(".m4a"),
        QStringLiteral(".aac"),   QStringLiteral(".ogg"),  QStringLiteral(".opus"),
        QStringLiteral(".aiff"),  QStringLiteral(".aif"),  QStringLiteral(".wv"),
        QStringLiteral(".ape"),   QStringLiteral(".wma"),  QStringLiteral(".caf")
    };
}

bool is_supported_audio_extension(const QString &path) {
    const QString low = QLatin1Char('.') + QFileInfo(path).suffix().toLower();
    return supported_audio_extensions().contains(low);
}

QString normalize_encoder_backend_id(const QString &raw, bool *was_invalid, QString *warning_out) {
    if (was_invalid) *was_invalid = false;
    if (warning_out) warning_out->clear();
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) {
        return QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD);
    }
    char canon[32]{};
    char lbl[64]{};
    const QByteArray u8 = trimmed.toUtf8();
    if (zlaf_normalize_backend(u8.constData(), canon, sizeof(canon), lbl, sizeof(lbl)) == ZLAF_OK && canon[0]) {
        return QString::fromUtf8(canon);
    }
    if (was_invalid) *was_invalid = true;
    if (warning_out) {
        *warning_out = QStringLiteral("Unrecognized saved encoder backend '%1' was ignored; using %2.")
                           .arg(trimmed, QString::fromLatin1(ZLAF_LABEL_V6_STANDARD));
    }
    return QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD);
}

bool is_v6_encoder_backend(const QString &backend_id) {
    const QString id = normalize_encoder_backend_id(backend_id);
    return id != QString::fromLatin1(ZLAF_BACKEND_CLASSIC);
}

QString encoder_generation_ui_label(const QString &backend_id) {
    return is_v6_encoder_backend(backend_id) ? QStringLiteral("V6") : QStringLiteral("V5");
}

QString encoder_container_ui_label(const QString &backend_id) {
    /* On-disk container remains .7ZLAF v5; V6 is encoder provenance / UI generation. */
    Q_UNUSED(backend_id);
    return QStringLiteral(".7ZLAF v5");
}

const std::vector<EncoderBackendSpec> &encoder_backend_specs() {
    static const QString kContainer = encoder_container_ui_label(QString());
    static const std::vector<EncoderBackendSpec> kSpecs = {
        {
            QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD),
            QString::fromLatin1(ZLAF_LABEL_V6_STANDARD),
            QStringLiteral("V6 Standard (8T)"),
            QStringLiteral(
                "Parallel V6 %1 encoder targeting up to 8 logical worker threads "
                "(prefers bundled HWI logical thread count with OS fallback), clamped by OS CPU affinity "
                "and available RAM safety limits with zero nested BLAS oversubscription. Concurrency target, not guaranteed CPU %."
            ).arg(kContainer),
            false
        },
        {
            QString::fromLatin1(ZLAF_BACKEND_V6_POTATO),
            QString::fromLatin1(ZLAF_LABEL_V6_POTATO),
            QStringLiteral("V6 Potato (1T)"),
            QStringLiteral(
                "Single-thread V6 %1 encoder retaining the Low-End Compatible single-worker algorithm "
                "(1 worker, zero subprocesses, 256K-frame source decode chunks, baseline CPU Cholesky LPC + grouped Sign-LMS, "
                "calibrated Rice partitioning, and bounded 4-8 MiB LZMA2 dictionaries; never routes to classic). "
                "Produces bit-exact %1 files readable by all v5 decoders."
            ).arg(kContainer),
            false
        },
        {
            QString::fromLatin1(ZLAF_BACKEND_V6_HIGH),
            QString::fromLatin1(ZLAF_LABEL_V6_HIGH),
            QStringLiteral("V6 High (1/2 CPU)"),
            QStringLiteral(
                "Parallel V6 %1 encoder targeting half of detected logical CPU threads "
                "(minimum 1; prefers bundled HWI logical thread count with OS fallback), clamped by OS CPU affinity "
                "and available RAM with zero nested BLAS oversubscription. Concurrency target, not guaranteed CPU %."
            ).arg(kContainer),
            false
        },
        {
            QString::fromLatin1(ZLAF_BACKEND_V6_EXPERIMENTAL),
            QString::fromLatin1(ZLAF_LABEL_V6_EXPERIMENTAL),
            QStringLiteral("V6 Experimental (ALL)"),
            QStringLiteral(
                "Parallel V6 %1 encoder targeting all detected logical CPU threads "
                "(prefers bundled HWI logical thread count with OS fallback), clamped by OS CPU affinity "
                "and available RAM safety limits with zero nested BLAS oversubscription. Concurrency target, not guaranteed CPU %."
            ).arg(kContainer),
            false
        },
        {
            QString::fromLatin1(ZLAF_BACKEND_CLASSIC),
            QString::fromLatin1(ZLAF_LABEL_CLASSIC),
            QStringLiteral("Standard v5"),
            QStringLiteral(
                "Classic %1 encoder using multi-core worker pools and parallel LZMA2 stream racing across CPU cores "
                "(supports Fast/Aggressive/Insane compression profile selection)."
            ).arg(kContainer),
            true
        }
    };
    return kSpecs;
}

EncoderBackendSpec get_encoder_backend_spec(const QString &id_or_alias) {
    const QString id = normalize_encoder_backend_id(id_or_alias);
    for (const auto &spec : encoder_backend_specs()) {
        if (spec.id == id) return spec;
    }
    return encoder_backend_specs().front();
}

QString resolve_effective_encoder_profile(const QString &backend_id, const QString &ui_profile) {
    const auto spec = get_encoder_backend_spec(backend_id);
    if (!spec.supports_profile_selection) {
        return QStringLiteral("Fast");
    }
    const QString p = ui_profile.trimmed();
    if (p.compare(QStringLiteral("Aggressive"), Qt::CaseInsensitive) == 0) return QStringLiteral("Aggressive");
    if (p.compare(QStringLiteral("Insane"), Qt::CaseInsensitive) == 0) return QStringLiteral("Insane");
    return QStringLiteral("Fast");
}

QString format_encoder_budget_notice(const QString &backend_id) {
    const auto spec = get_encoder_backend_spec(backend_id);
    zlaf_worker_budget_t b{};
    const QByteArray bid = spec.id.toUtf8();
    const int32_t hwi = zlaf_detect_hwi_logical_cpus();
    zlaf_resolve_worker_budget(bid.constData(), hwi, 0, 0, 0, 0, &b);
    const QString src_lbl = (QString::fromUtf8(b.logical_source) == QStringLiteral("hwi"))
                                ? QStringLiteral("HWI")
                                : QStringLiteral("OS fallback");
    if (spec.id == QString::fromLatin1(ZLAF_BACKEND_CLASSIC)) {
        return QStringLiteral(
            "Uses %1 (%2 logical threads via %3, %4 OS-affinity CPUs; supports Fast, Aggressive, and Insane compression profiles "
            "with independent SHA-256 decode verification)."
        ).arg(spec.label).arg(b.logical_cpus).arg(src_lbl).arg(b.affinity_cpus);
    }
    return QStringLiteral(
        "Uses %1 (target %2 thread(s); resolved budget %3 worker(s); %4 logical threads via %5, %6 OS-affinity CPUs; "
        "256K-frame streaming chunks, shared-memory Rice pilot, bounded 4-8 MiB LZMA2 streams, worker BLAS pinned to 1 thread, SHA-256 verification). "
        "Thread counts are concurrency targets, not guaranteed CPU %. Compression profile selection is disabled in V6 modes (stored Classic profile is preserved)."
    ).arg(spec.label).arg(b.target_workers).arg(b.effective_workers).arg(b.logical_cpus).arg(src_lbl).arg(b.affinity_cpus);
}

QString CdDiscToc::signature() const {
    QStringList parts;
    parts << normalize_optical_device_id(device) << QString::number(audio_leadout_lba);
    for (const auto &tr : tracks) {
        parts << QStringLiteral("%1:%2:%3").arg(tr.track_number).arg(tr.start_lba).arg(tr.sectors);
    }
    return parts.join(QLatin1Char('|'));
}

QString QueueItem::identity() const {
    if (is_cd_track) {
        return QStringLiteral("cd:%1:%2:%3")
            .arg(normalize_optical_device_id(cd_device), disc_signature)
            .arg(track_number);
    }
    const QString abs = QFileInfo(file_path).absoluteFilePath();
#ifdef _WIN32
    return abs.toLower();
#else
    return abs;
#endif
}

QString QueueItem::display_name() const {
    if (is_cd_track) {
        const QString t = title.trimmed().isEmpty()
                              ? QStringLiteral("Track %1").arg(track_number, 2, 10, QLatin1Char('0'))
                              : title.trimmed();
        return QStringLiteral("[CD %1] %2 - %3")
            .arg(cd_device)
            .arg(track_number, 2, 10, QLatin1Char('0'))
            .arg(t);
    }
    return QFileInfo(file_path).fileName();
}

QString QueueItem::tooltip_text() const {
    if (is_cd_track) {
        return QStringLiteral("Audio CD %1 — Track %2 (LBA %3, %4 sectors)")
            .arg(cd_device)
            .arg(track_number)
            .arg(start_lba)
            .arg(sectors);
    }
    return QDir::toNativeSeparators(QFileInfo(file_path).absoluteFilePath());
}

int AudioQueue::add_files(const QStringList &paths) {
    int added = 0;
    for (const QString &raw : paths) {
        QFileInfo fi(raw);
        if (!fi.exists() || !fi.isFile() || fi.isSymLink()) continue;
        if (!is_supported_audio_extension(fi.fileName())) continue;
        QueueItem item;
        item.is_cd_track = false;
        item.file_path = fi.absoluteFilePath();
        if (index_of_identity(item.identity()) >= 0) continue;
        items.push_back(std::move(item));
        ++added;
    }
    return added;
}

int AudioQueue::add_folder(const QString &folder_path, bool recursive) {
    QDir dir(folder_path);
    if (!dir.exists()) return 0;
    QStringList found;
    QDirIterator it(
        dir.absolutePath(),
        QDir::Files | QDir::NoDotAndDotDot | QDir::NoSymLinks,
        recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags
    );
    while (it.hasNext()) {
        const QString p = it.next();
        if (is_supported_audio_extension(p)) {
            found.push_back(p);
        }
    }
    found.sort(Qt::CaseInsensitive);
    return add_files(found);
}

bool AudioQueue::has_cd_tracks(const QString &device) const {
    const QString norm = normalize_optical_device_id(device);
    for (const auto &it : items) {
        if (it.is_cd_track && normalize_optical_device_id(it.cd_device) == norm) {
            return true;
        }
    }
    return false;
}

std::vector<QueueItem> AudioQueue::sync_cd_disc_tracks(
    const CdDiscToc &toc,
    const OnlineMetadataCandidate *meta,
    const QByteArray &artwork,
    bool only_if_present
) {
    const QString norm_dev = normalize_optical_device_id(toc.device);
    const bool present = has_cd_tracks(toc.device);
    if (only_if_present && !present) {
        return {};
    }
    const QString sig = toc.signature();
    std::vector<QueueItem> built;
    built.reserve(toc.tracks.size());
    for (size_t i = 0; i < toc.tracks.size(); ++i) {
        const auto &tr = toc.tracks[i];
        QueueItem qi;
        qi.is_cd_track = true;
        qi.cd_device = toc.device;
        qi.disc_signature = sig;
        qi.track_number = tr.track_number;
        qi.start_lba = tr.start_lba;
        qi.sectors = tr.sectors;
        qi.duration_sec = tr.duration_sec;
        qi.title = tr.title;
        if (meta != nullptr) {
            qi.artist = meta->artist;
            qi.album = meta->album;
            qi.year = meta->year;
            if (i < meta->tracks.size() && !meta->tracks[i].title.trimmed().isEmpty()) {
                qi.title = meta->tracks[i].title.trimmed();
            }
        }
        if (qi.title.trimmed().isEmpty()) {
            qi.title = QStringLiteral("Track %1").arg(tr.track_number, 2, 10, QLatin1Char('0'));
        }
        qi.art_bytes = artwork;
        built.push_back(qi);
    }

    int insert_at = static_cast<int>(items.size());
    for (int idx = static_cast<int>(items.size()) - 1; idx >= 0; --idx) {
        if (items[static_cast<size_t>(idx)].is_cd_track &&
            normalize_optical_device_id(items[static_cast<size_t>(idx)].cd_device) == norm_dev) {
            insert_at = idx;
            items.erase(items.begin() + idx);
        }
    }
    insert_at = std::clamp(insert_at, 0, static_cast<int>(items.size()));
    items.insert(items.begin() + insert_at, built.begin(), built.end());
    return built;
}

bool AudioQueue::remove_cd_tracks(const QString &device) {
    const QString norm = normalize_optical_device_id(device);
    bool removed = false;
    for (int idx = static_cast<int>(items.size()) - 1; idx >= 0; --idx) {
        if (items[static_cast<size_t>(idx)].is_cd_track &&
            normalize_optical_device_id(items[static_cast<size_t>(idx)].cd_device) == norm) {
            items.erase(items.begin() + idx);
            removed = true;
        }
    }
    return removed;
}

void AudioQueue::remove_rows(std::vector<int> rows) {
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    for (int i = static_cast<int>(rows.size()) - 1; i >= 0; --i) {
        const int r = rows[static_cast<size_t>(i)];
        if (r >= 0 && r < static_cast<int>(items.size())) {
            items.erase(items.begin() + r);
        }
    }
}

void AudioQueue::clear() { items.clear(); }

int AudioQueue::index_of_identity(const QString &id) const {
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].identity() == id) return static_cast<int>(i);
    }
    return -1;
}

std::vector<AudioEndpointChoice> enumerate_audio_endpoints() {
    std::vector<AudioEndpointChoice> out;
    zlaf_audio_device_info_t *devs = nullptr;
    size_t count = 0;
    if (zlaf_list_audio_output_devices(&devs, &count) != ZLAF_OK || !devs) {
        return out;
    }
    out.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        AudioEndpointChoice c;
        c.key = QString::fromUtf8(devs[i].hw_id);
        c.name = QString::fromUtf8(devs[i].name);
        c.host_api = QString::fromUtf8(devs[i].host_api);
        c.supports_exclusive = devs[i].supports_exclusive_bitperfect != 0;
        c.is_default = devs[i].is_default_output != 0;
        c.default_sample_rate = devs[i].default_sample_rate;
        c.max_channels = devs[i].max_output_channels;
        out.push_back(std::move(c));
    }
    zlaf_free_audio_devices(devs);
    return out;
}

QString normalize_optical_device_id(const QString &device) {
    QString t = device.trimmed();
    while (t.endsWith(QLatin1Char('\\')) || t.endsWith(QLatin1Char('/'))) {
        if (t.size() <= 1) break;
        t.chop(1);
    }
#ifdef _WIN32
    return t.toUpper();
#else
    return t;
#endif
}

QString optical_drive_owner(const QString &device) {
    const QString key = normalize_optical_device_id(device);
    if (key.isEmpty()) return {};
    std::lock_guard<std::mutex> lk(g_optical_mutex);
    return g_optical_owners.value(key);
}

bool try_claim_optical_drive(const QString &device, const QString &owner, QString *busy_owner_out) {
    const QString key = normalize_optical_device_id(device);
    if (key.isEmpty()) return false;
    std::lock_guard<std::mutex> lk(g_optical_mutex);
    const QString cur = g_optical_owners.value(key);
    if (!cur.isEmpty() && cur != owner) {
        if (busy_owner_out) *busy_owner_out = cur;
        return false;
    }
    g_optical_owners.insert(key, owner);
    return true;
}

void release_optical_drive(const QString &device, const QString &owner) {
    const QString key = normalize_optical_device_id(device);
    if (key.isEmpty()) return;
    std::lock_guard<std::mutex> lk(g_optical_mutex);
    if (owner.isEmpty() || g_optical_owners.value(key) == owner) {
        g_optical_owners.remove(key);
    }
}

QByteArray download_first_available_artwork(const QStringList &urls, CancellationToken &cancel) {
    for (const QString &u : urls) {
        if (cancel.is_cancelled()) return {};
        if (!u.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) continue;
        const QString host = QUrl(u).host().toLower();
        const bool is_mb_caa =
            host == QStringLiteral("musicbrainz.org") ||
            host.endsWith(QStringLiteral(".musicbrainz.org")) ||
            host == QStringLiteral("coverartarchive.org") ||
            host.endsWith(QStringLiteral(".coverartarchive.org"));
        QByteArray bytes;
        if (is_mb_caa) {
            uint8_t *body = nullptr;
            size_t len = 0;
            uint32_t st = 0;
            char err[512]{};
            const QByteArray u8 = u.toUtf8();
            const int rc = zlaf_https_get_mb_caa(u8.constData(), 10000u, &body, &len, &st, err, sizeof(err));
            if (rc == ZLAF_OK && st >= 200u && st < 300u && body && len > 0) {
                bytes = QByteArray(reinterpret_cast<const char *>(body), static_cast<qsizetype>(len));
            }
            if (body) zlaf_free_buffer(body);
        } else {
            bytes = https_get_bytes(u, 10000);
        }
        if (bytes.size() > 64) {
            return bytes;
        }
    }
    return {};
}

OnlineMetadataCandidate lookup_cd_disc_online(
    const CdDiscToc &toc,
    CancellationToken &cancel,
    const std::function<void(const QString &)> &progress
) {
    if (cancel.is_cancelled()) return {};
    if (progress) progress(QStringLiteral("Querying MusicBrainz DiscID (%1)...").arg(toc.musicbrainz_disc_id));
    zlaf_musicbrainz_release_t rel{};
    char err[512]{};
    const QByteArray did = toc.musicbrainz_disc_id.toUtf8();
    const int rc = zlaf_lookup_musicbrainz_discid(
        did.constData(),
        static_cast<int32_t>(toc.tracks.size()),
        &rel,
        err,
        sizeof(err)
    );
    if (rc == ZLAF_OK && rel.found) {
        OnlineMetadataCandidate cand;
        cand.source = QStringLiteral("MusicBrainz DiscID");
        cand.artist = QString::fromUtf8(rel.artist).trimmed();
        cand.album = QString::fromUtf8(rel.album).trimmed();
        cand.year = QString::fromUtf8(rel.year).trimmed();
        if (rel.cover_art_url[0]) {
            cand.art_urls << QString::fromUtf8(rel.cover_art_url);
        }
        if (rel.track_count == static_cast<int32_t>(toc.tracks.size())) {
            for (int i = 0; i < rel.track_count; ++i) {
                CdTrackEntry te = toc.tracks[static_cast<size_t>(i)];
                te.title = QString::fromUtf8(rel.track_titles[i]).trimmed();
                cand.tracks.push_back(std::move(te));
            }
        }
        if (!cand.art_urls.isEmpty() && !cancel.is_cancelled()) {
            if (progress) progress(QStringLiteral("Downloading cover artwork from Cover Art Archive..."));
            cand.art_bytes = download_first_available_artwork(cand.art_urls, cancel);
        }
        if (cand.art_bytes.isEmpty() && !cand.artist.isEmpty() && !cand.album.isEmpty() && !cancel.is_cancelled()) {
            auto hits = search_online_metadata(cand.artist + QLatin1Char(' ') + cand.album, QStringLiteral("album"), QStringLiteral("itunes"), nullptr, cancel, progress);
            if (!hits.empty() && !hits.front().art_urls.isEmpty()) {
                cand.art_bytes = download_first_available_artwork(hits.front().art_urls, cancel);
            }
        }
        return cand;
    }
    return {};
}

namespace {

QString lucene_escape_qt(const QString &plain) {
    char buf[1024]{};
    const QByteArray u8 = plain.toUtf8();
    if (zlaf_metadata_lucene_escape(u8.constData(), buf, sizeof(buf)) != ZLAF_OK) {
        return plain;
    }
    return QString::fromUtf8(buf);
}

QString mb_pass_b_query(const QString &title, const QString &artist, bool is_album_entity) {
    auto tokens = [](const QString &s) {
        QStringList out;
        for (const QString &part : s.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
            const QString t = part.trimmed();
            if (t.size() >= 2) out << lucene_escape_qt(t);
        }
        return out;
    };
    QStringList clauses;
    const QStringList tt = tokens(title);
    const QStringList at = tokens(artist);
    if (!tt.isEmpty()) {
        QStringList fld;
        const QString prefix = is_album_entity ? QStringLiteral("release:") : QStringLiteral("recording:");
        for (const QString &t : tt) fld << prefix + t;
        clauses << (fld.size() == 1 ? fld.front() : QStringLiteral("(%1)").arg(fld.join(QStringLiteral(" AND "))));
    }
    if (!at.isEmpty()) {
        QStringList ar;
        for (const QString &t : at) ar << QStringLiteral("artist:") + t;
        clauses << (ar.size() == 1 ? ar.front() : QStringLiteral("(%1)").arg(ar.join(QStringLiteral(" AND "))));
    }
    return clauses.join(QStringLiteral(" AND "));
}

bool candidate_dedup_key_exists(const std::vector<OnlineMetadataCandidate> &list, const OnlineMetadataCandidate &c) {
    for (const auto &e : list) {
        if (e.source.compare(c.source, Qt::CaseInsensitive) == 0 &&
            e.artist.compare(c.artist, Qt::CaseInsensitive) == 0 &&
            e.title.compare(c.title, Qt::CaseInsensitive) == 0 &&
            e.album.compare(c.album, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

void score_and_sort_candidates(
    std::vector<OnlineMetadataCandidate> &results,
    const zlaf_metadata_query_t &qmeta,
    const OnlineMetadataSearchHints &hints
) {
    const int32_t qdur = hints.duration_ms;
    const int32_t qtrack = hints.track_number;
    bool any_official_album = false;
    for (const auto &c : results) {
        if (c.release_status.compare(QStringLiteral("Official"), Qt::CaseInsensitive) == 0 &&
            c.release_primary_type.compare(QStringLiteral("Album"), Qt::CaseInsensitive) == 0) {
            any_official_album = true;
            break;
        }
    }
    for (auto &c : results) {
        zlaf_metadata_candidate_fields_t fields{};
        const QByteArray t = c.title.toUtf8();
        const QByteArray a = c.artist.toUtf8();
        const QByteArray al = c.album.toUtf8();
        const QByteArray st = c.release_status.toUtf8();
        const QByteArray pt = c.release_primary_type.toUtf8();
        fields.title = t.constData();
        fields.artist = a.constData();
        fields.album = al.constData();
        fields.duration_ms = c.duration_ms;
        fields.track_number = c.track_number;
        fields.release_status = st.isEmpty() ? nullptr : st.constData();
        fields.release_primary_type = pt.isEmpty() ? nullptr : pt.constData();
        c.score = zlaf_metadata_score_candidate(&qmeta, qdur, qtrack, &fields, any_official_album ? 1 : 0);
    }
    std::stable_sort(results.begin(), results.end(), [](const OnlineMetadataCandidate &x, const OnlineMetadataCandidate &y) {
        return x.score > y.score;
    });
}

QByteArray mb_caa_https_get(const QString &url, int timeout_ms, QString *err) {
    uint8_t *body = nullptr;
    size_t len = 0;
    uint32_t status = 0;
    char cerr[512]{};
    const QByteArray u8 = url.toUtf8();
    const int rc = zlaf_https_get_mb_caa(u8.constData(), static_cast<uint32_t>(timeout_ms), &body, &len, &status, cerr, sizeof(cerr));
    if (rc != ZLAF_OK) {
        if (err) *err = QString::fromUtf8(cerr);
        return {};
    }
    QByteArray out(reinterpret_cast<const char *>(body), static_cast<int>(len));
    zlaf_free_buffer(body);
    if (status < 200u || status >= 300u) {
        if (err) *err = QStringLiteral("HTTP %1").arg(status);
        return {};
    }
    return out;
}

} // namespace

std::vector<OnlineMetadataCandidate> search_online_metadata(
    const QString &query,
    const QString &mode,
    const QString &provider,
    const CdDiscToc *toc,
    CancellationToken &cancel,
    const std::function<void(const QString &)> &progress,
    const OnlineMetadataSearchHints *hints_in
) {
    std::vector<OnlineMetadataCandidate> results;
    const QString prov = provider.trimmed().toLower();
    const QString q = query.trimmed();
    const bool is_album_entity = (mode == QStringLiteral("batch") || mode == QStringLiteral("album") || mode == QStringLiteral("cd"));
    OnlineMetadataSearchHints hints = hints_in ? *hints_in : OnlineMetadataSearchHints{};

    zlaf_metadata_query_t qmeta{};
    {
        const QByteArray qu8 = q.toUtf8();
        zlaf_metadata_parse_search_query(qu8.constData(), is_album_entity ? 1 : 0, &qmeta);
        if (!hints.title.isEmpty()) {
            const QByteArray t = hints.title.toUtf8();
            char clean[512]{};
            if (zlaf_metadata_sanitize_label(t.constData(), 0, clean, sizeof(clean)) == ZLAF_OK) {
                std::snprintf(qmeta.title, sizeof(qmeta.title), "%s", clean);
            }
        }
        if (!hints.artist.isEmpty()) {
            const QByteArray a = hints.artist.toUtf8();
            char clean[512]{};
            if (zlaf_metadata_sanitize_label(a.constData(), 0, clean, sizeof(clean)) == ZLAF_OK) {
                std::snprintf(qmeta.artist, sizeof(qmeta.artist), "%s", clean);
            }
        }
        if (!hints.album.isEmpty()) {
            const QByteArray al = hints.album.toUtf8();
            char clean[512]{};
            if (zlaf_metadata_sanitize_label(al.constData(), 0, clean, sizeof(clean)) == ZLAF_OK) {
                std::snprintf(qmeta.album, sizeof(qmeta.album), "%s", clean);
            }
        }
    }

    if ((prov == QStringLiteral("cd_toc") || prov == QStringLiteral("cd_all")) && toc && !toc->tracks.empty()) {
        auto mb = lookup_cd_disc_online(*toc, cancel, progress);
        if (!mb.album.isEmpty() || !mb.artist.isEmpty()) {
            results.push_back(std::move(mb));
        }
    }

    auto push_unique = [&](OnlineMetadataCandidate c) {
        if (candidate_dedup_key_exists(results, c)) return;
        results.push_back(std::move(c));
    };

    auto fetch_itunes = [&](const QString &term) {
        if (term.isEmpty() || cancel.is_cancelled()) return;
        if (progress) {
            progress(QStringLiteral("Searching iTunes (%1) for '%2'...")
                         .arg(is_album_entity ? QStringLiteral("album") : QStringLiteral("song"), term));
        }
        QUrl url(QStringLiteral("https://itunes.apple.com/search"));
        QUrlQuery uq;
        uq.addQueryItem(QStringLiteral("term"), term);
        uq.addQueryItem(QStringLiteral("media"), QStringLiteral("music"));
        uq.addQueryItem(QStringLiteral("entity"), is_album_entity ? QStringLiteral("album") : QStringLiteral("song"));
        uq.addQueryItem(QStringLiteral("limit"), QStringLiteral("15"));
        url.setQuery(uq);
        QString err;
        const QByteArray raw = https_get_bytes(url.toString(QUrl::FullyEncoded), 10000, &err);
        if (raw.isEmpty() && prov == QStringLiteral("itunes") && !err.isEmpty()) {
            throw std::runtime_error(err.toStdString());
        }
        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (!doc.isObject()) return;
        const QJsonArray arr = doc.object().value(QStringLiteral("results")).toArray();
        for (const QJsonValue &val : arr) {
            const QJsonObject obj = val.toObject();
            OnlineMetadataCandidate c;
            c.source = QStringLiteral("iTunes");
            c.artist = obj.value(QStringLiteral("artistName")).toString().trimmed();
            c.album = obj.value(QStringLiteral("collectionName")).toString().trimmed();
            c.title = obj.value(QStringLiteral("trackName")).toString().trimmed();
            if (is_album_entity && c.title.isEmpty()) c.title = c.album;
            const QString rel_date = obj.value(QStringLiteral("releaseDate")).toString().trimmed();
            if (rel_date.size() >= 4) c.year = rel_date.left(4);
            c.duration_ms = obj.value(QStringLiteral("trackTimeMillis")).toInt(-1);
            c.track_number = obj.value(QStringLiteral("trackNumber")).toInt(0);
            c.release_primary_type = QStringLiteral("Album");
            c.release_status = QStringLiteral("Official");
            QString art100 = obj.value(QStringLiteral("artworkUrl100")).toString().trimmed();
            if (!art100.isEmpty()) {
                QString hi = art100;
                hi.replace(QStringLiteral("100x100bb"), QStringLiteral("1200x1200bb"));
                QString mid = art100;
                mid.replace(QStringLiteral("100x100bb"), QStringLiteral("600x600bb"));
                c.art_urls << hi << mid << art100;
            }
            if (!c.artist.isEmpty() || !c.album.isEmpty() || !c.title.isEmpty()) {
                push_unique(std::move(c));
            }
        }
    };

    auto fetch_mb = [&](const QString &lucene_query, bool structured) {
        if (lucene_query.isEmpty() || cancel.is_cancelled()) return;
        if (progress) {
            progress(QStringLiteral("Searching MusicBrainz (%1) for '%2'...")
                         .arg(structured ? QStringLiteral("Pass A") : QStringLiteral("Pass B"), lucene_query));
        }
        QUrl url(is_album_entity
                     ? QStringLiteral("https://musicbrainz.org/ws/2/release/")
                     : QStringLiteral("https://musicbrainz.org/ws/2/recording/"));
        QUrlQuery uq;
        uq.addQueryItem(QStringLiteral("query"), lucene_query);
        uq.addQueryItem(QStringLiteral("limit"), QStringLiteral("15"));
        uq.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
        if (is_album_entity) {
            uq.addQueryItem(QStringLiteral("inc"), QStringLiteral("artist-credits+release-groups"));
        } else {
            uq.addQueryItem(QStringLiteral("inc"), QStringLiteral("releases+artist-credits+release-groups"));
        }
        url.setQuery(uq);
        QString err;
        const QByteArray raw = mb_caa_https_get(url.toString(QUrl::FullyEncoded), 12000, &err);
        if (raw.isEmpty() && !err.isEmpty() && (prov == QStringLiteral("musicbrainz") || prov == QStringLiteral("cd_all"))) {
            /* Soft-fail for cascade providers; hard-fail only for dedicated MB search. */
            if (prov == QStringLiteral("musicbrainz")) throw std::runtime_error(err.toStdString());
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (!doc.isObject()) return;
        const QJsonArray arr = doc.object()
                                   .value(is_album_entity ? QStringLiteral("releases") : QStringLiteral("recordings"))
                                   .toArray();
        for (const QJsonValue &val : arr) {
            const QJsonObject obj = val.toObject();
            OnlineMetadataCandidate c;
            c.source = QStringLiteral("MusicBrainz");
            const QJsonArray credits = obj.value(QStringLiteral("artist-credit")).toArray();
            if (!credits.isEmpty()) {
                QString ac;
                for (const QJsonValue &cv : credits) {
                    const QJsonObject co = cv.toObject();
                    ac += co.value(QStringLiteral("name")).toString();
                    ac += co.value(QStringLiteral("joinphrase")).toString();
                }
                c.artist = ac.trimmed();
            }
            if (is_album_entity) {
                c.album = obj.value(QStringLiteral("title")).toString().trimmed();
                c.title = c.album;
                const QString d = obj.value(QStringLiteral("date")).toString().trimmed();
                if (d.size() >= 4) c.year = d.left(4);
                c.release_status = obj.value(QStringLiteral("status")).toString().trimmed();
                const QJsonObject rg = obj.value(QStringLiteral("release-group")).toObject();
                c.release_primary_type = rg.value(QStringLiteral("primary-type")).toString().trimmed();
                const bool has_caa = obj.value(QStringLiteral("cover-art-archive")).toObject().value(QStringLiteral("artwork")).toBool(false);
                const QString rid = obj.value(QStringLiteral("id")).toString().trimmed();
                if (has_caa && !rid.isEmpty()) {
                    c.art_urls << QStringLiteral("https://coverartarchive.org/release/%1/front-500").arg(rid);
                }
            } else {
                c.title = obj.value(QStringLiteral("title")).toString().trimmed();
                c.duration_ms = obj.value(QStringLiteral("length")).toInt(-1);
                const QJsonArray rels = obj.value(QStringLiteral("releases")).toArray();
                if (!rels.isEmpty()) {
                    const QJsonObject r0 = rels.first().toObject();
                    c.album = r0.value(QStringLiteral("title")).toString().trimmed();
                    const QString d = r0.value(QStringLiteral("date")).toString().trimmed();
                    if (d.size() >= 4) c.year = d.left(4);
                    c.release_status = r0.value(QStringLiteral("status")).toString().trimmed();
                    const QString rid = r0.value(QStringLiteral("id")).toString().trimmed();
                    const bool has_caa = r0.value(QStringLiteral("cover-art-archive")).toObject().value(QStringLiteral("artwork")).toBool(false);
                    if (has_caa && !rid.isEmpty()) {
                        c.art_urls << QStringLiteral("https://coverartarchive.org/release/%1/front-500").arg(rid);
                    }
                }
            }
            if (!c.artist.isEmpty() || !c.album.isEmpty() || !c.title.isEmpty()) {
                push_unique(std::move(c));
            }
        }
    };

    const bool want_itunes = (prov == QStringLiteral("itunes") || prov == QStringLiteral("cd_all"));
    const bool want_mb = prov == QStringLiteral("musicbrainz");

    /* Pass A — structured fielded query */
    if (!q.isEmpty() && !cancel.is_cancelled()) {
        char esc_title[768]{};
        char esc_artist[768]{};
        char esc_album[768]{};
        zlaf_metadata_lucene_escape(qmeta.title, esc_title, sizeof(esc_title));
        zlaf_metadata_lucene_escape(qmeta.artist, esc_artist, sizeof(esc_artist));
        zlaf_metadata_lucene_escape(qmeta.album, esc_album, sizeof(esc_album));
        QString pass_a_mb;
        if (is_album_entity) {
            const char *release_field = esc_album[0] ? esc_album : esc_title;
            if (release_field[0] && esc_artist[0]) {
                pass_a_mb = QStringLiteral("release:\"%1\" AND artist:\"%2\"")
                                .arg(QString::fromUtf8(release_field), QString::fromUtf8(esc_artist));
            } else if (release_field[0]) {
                pass_a_mb = QStringLiteral("release:\"%1\"").arg(QString::fromUtf8(release_field));
            }
        } else if (esc_title[0] && esc_artist[0]) {
            pass_a_mb = QStringLiteral("recording:\"%1\" AND artist:\"%2\"").arg(QString::fromUtf8(esc_title), QString::fromUtf8(esc_artist));
            if (esc_album[0]) {
                pass_a_mb += QStringLiteral(" AND release:\"") + QString::fromUtf8(esc_album) + QLatin1Char('"');
            }
        } else if (esc_title[0]) {
            pass_a_mb = QStringLiteral("recording:\"%1\"").arg(QString::fromUtf8(esc_title));
        }
        QString itunes_term = QString::fromUtf8(qmeta.artist);
        if (!itunes_term.isEmpty()) itunes_term += QLatin1Char(' ');
        itunes_term += QString::fromUtf8(is_album_entity && qmeta.album[0] ? qmeta.album : qmeta.title);
        if (itunes_term.trimmed().isEmpty()) itunes_term = q;

        if (want_itunes) fetch_itunes(itunes_term.trimmed());
        if (want_mb) fetch_mb(pass_a_mb, true);
        score_and_sort_candidates(results, qmeta, hints);

        /* Pass B — fuzzy token fallback when best score < 0.62 */
        const double best = results.empty() ? 0.0 : results.front().score;
        if (best < 0.62 && !cancel.is_cancelled()) {
            const QString fuzzy_title = QString::fromUtf8(is_album_entity && qmeta.album[0] ? qmeta.album : qmeta.title);
            const QString fuzzy_artist = QString::fromUtf8(qmeta.artist);
            if (want_itunes) {
                QString it = fuzzy_artist;
                if (!fuzzy_title.isEmpty()) {
                    if (!it.isEmpty()) it += QLatin1Char(' ');
                    it += fuzzy_title;
                }
                if (it.trimmed().isEmpty()) it = q;
                fetch_itunes(it.trimmed());
            }
            if (want_mb) {
                const QString pass_b = mb_pass_b_query(fuzzy_title, fuzzy_artist, is_album_entity);
                if (!pass_b.isEmpty()) fetch_mb(pass_b, false);
            }
            score_and_sort_candidates(results, qmeta, hints);
        }
    }

    return results;
}

bool resolve_sidecar_7zart_artwork(const QString &track_path, TrackMetadataInfo &info, bool decode_pixels) {
    const QFileInfo fi(track_path);
    if (!fi.exists()) return false;
    QString art_file = info.tags.value(QStringLiteral("art_file")).trimmed();
    QString sibling;
    if (!art_file.isEmpty()) {
        const QByteArray art_u8 = art_file.toUtf8();
        if (zlaf_validate_art_filename(art_u8.constData()) == ZLAF_OK) {
            const QString cand = QDir(fi.absolutePath()).filePath(art_file);
            const QFileInfo sib_fi(cand);
            if (sib_fi.exists() && sib_fi.isFile() &&
                QFileInfo(sib_fi.canonicalFilePath()).absolutePath() ==
                    QFileInfo(fi.absolutePath()).canonicalFilePath()) {
                sibling = cand;
            }
        }
    }
    if (sibling.isEmpty()) {
        const QString stem_cand = QDir(fi.absolutePath()).filePath(fi.completeBaseName() + QStringLiteral(".7zart"));
        const QFileInfo stem_fi(stem_cand);
        if (stem_fi.exists() && stem_fi.isFile() &&
            QFileInfo(stem_fi.canonicalFilePath()).absolutePath() ==
                QFileInfo(fi.absolutePath()).canonicalFilePath()) {
            sibling = stem_cand;
            art_file = stem_fi.fileName();
        }
    }
    if (sibling.isEmpty()) return false;
    if (!decode_pixels) return true;

    uint8_t *pix = nullptr;
    size_t pix_len = 0;
    char mime[32]{};
    int32_t w = 0, h = 0;
    const QByteArray path_u8 = sibling.toUtf8();
    if (zlaf_decode_7zart_file(path_u8.constData(), &pix, &pix_len, mime, sizeof(mime), &w, &h) == ZLAF_OK &&
        pix && pix_len > 0) {
        info.art_bytes = QByteArray(reinterpret_cast<const char *>(pix), static_cast<qsizetype>(pix_len));
        info.art_source = QStringLiteral("Sidecar 7ZART: %1").arg(art_file);
        info.art_provenance = info.art_source;
        if (info.art_codec.isEmpty()) info.art_codec = QStringLiteral("7ZART");
        zlaf_free_buffer(pix);
        return true;
    }
    if (pix) zlaf_free_buffer(pix);
    return false;
}

TrackMetadataInfo inspect_audio_tags_and_art(const QString &path) {
    TrackMetadataInfo info;
    const QFileInfo fi(path);
    info.tags[QStringLiteral("title")] = fi.completeBaseName();
    if (!fi.exists()) return info;

    const QByteArray u8 = fi.absoluteFilePath().toUtf8();
    if (fi.suffix().compare(QStringLiteral("7zlaf"), Qt::CaseInsensitive) == 0) {
        zlaf_probe_info_t probe{};
        if (zlaf_probe_file(u8.constData(), 1, &probe) == ZLAF_OK) {
            info.sample_rate = probe.sample_rate;
            info.channels = probe.channels;
            info.sample_width = probe.sample_width;
            info.duration_sec = probe.duration_sec;
            info.mode_label = QString::fromUtf8(probe.mode_label);
            info.encoder_generation = QString::fromUtf8(probe.encoder_generation).trimmed();
            info.encoder_backend = QString::fromUtf8(probe.encoder_backend).trimmed();
            info.encoder_mode = QString::fromUtf8(probe.encoder_mode).trimmed();
            info.num_frames = probe.num_frames;
            info.container_version_num = probe.version > 0 ? static_cast<uint32_t>(probe.version) : 0;
            if (probe.version > 0) info.container_version = QStringLiteral("v%1").arg(probe.version);
            if (info.encoder_generation.compare(QStringLiteral("V6"), Qt::CaseInsensitive) == 0) {
                info.container_version = QStringLiteral("v6");
            }
            if (probe.sample_width > 0) info.bits_per_sample = static_cast<uint16_t>(probe.sample_width * 8);
            if (probe.tags_json && probe.tags_json_len > 0) {
                const QJsonDocument doc = QJsonDocument::fromJson(QByteArray(probe.tags_json, static_cast<qsizetype>(probe.tags_json_len)));
                if (doc.isObject()) {
                    const QJsonObject obj = doc.object();
                    for (auto it = obj.begin(); it != obj.end(); ++it) {
                        const QString val = it.value().toString().trimmed();
                        if (!val.isEmpty()) info.tags[it.key()] = val;
                    }
                }
            }
            if (info.encoder_generation.isEmpty()) info.encoder_generation = info.tags.value(QStringLiteral("encoder_generation")).trimmed();
            if (info.encoder_backend.isEmpty()) info.encoder_backend = info.tags.value(QStringLiteral("encoder_backend")).trimmed();
            if (info.encoder_mode.isEmpty()) info.encoder_mode = info.tags.value(QStringLiteral("encoder_mode")).trimmed();
            if (probe.artwork_data && probe.artwork_len > 0) {
                info.art_bytes = QByteArray(reinterpret_cast<const char *>(probe.artwork_data), static_cast<qsizetype>(probe.artwork_len));
                info.art_source = QString::fromUtf8(probe.artwork_source[0] ? probe.artwork_source : "Embedded .7ZLAF");
            }
            zlaf_free_probe_info(&probe);
        }
    } else {
        zlaf_media_tags_t mt{};
        if (zlaf_read_media_tags(u8.constData(), &mt) == ZLAF_OK) {
            if (mt.title[0]) info.tags[QStringLiteral("title")] = QString::fromUtf8(mt.title);
            if (mt.artist[0]) info.tags[QStringLiteral("artist")] = QString::fromUtf8(mt.artist);
            if (mt.album[0]) info.tags[QStringLiteral("album")] = QString::fromUtf8(mt.album);
            if (mt.year[0]) info.tags[QStringLiteral("year")] = QString::fromUtf8(mt.year);
            if (mt.genre[0]) info.tags[QStringLiteral("genre")] = QString::fromUtf8(mt.genre);
            if (mt.track_number[0]) info.tags[QStringLiteral("tracknumber")] = QString::fromUtf8(mt.track_number);
            info.sample_rate = mt.sample_rate;
            info.channels = mt.channels;
            info.sample_width = mt.bits_per_sample ? static_cast<uint16_t>((mt.bits_per_sample + 7) / 8) : 2;
            info.bits_per_sample = mt.bits_per_sample ? mt.bits_per_sample : static_cast<uint16_t>(info.sample_width * 8);
            info.duration_sec = mt.duration_sec;
            if (mt.artwork_data && mt.artwork_len > 0) {
                info.art_bytes = QByteArray(reinterpret_cast<const char *>(mt.artwork_data), static_cast<qsizetype>(mt.artwork_len));
                info.art_source = QString::fromUtf8(mt.artwork_source[0] ? mt.artwork_source : "Embedded");
            }
            zlaf_free_media_tags(&mt);
        }
    }

    if (info.art_bytes.isEmpty()) {
        resolve_sidecar_7zart_artwork(path, info, true);
    }

    if (info.art_bytes.isEmpty()) {
        uint8_t *fart = nullptr;
        size_t flen = 0;
        char fsrc[64]{};
        char fmime[32]{};
        if (zlaf_find_folder_artwork(u8.constData(), &fart, &flen, fsrc, sizeof(fsrc), fmime, sizeof(fmime)) == ZLAF_OK && fart && flen > 0) {
            info.art_bytes = QByteArray(reinterpret_cast<const char *>(fart), static_cast<qsizetype>(flen));
            info.art_source = QString::fromUtf8(fsrc);
            zlaf_free_buffer(fart);
        }
    }

    if (!info.art_bytes.isEmpty()) {
        if (info.art_orig_bytes == 0) info.art_orig_bytes = static_cast<uint64_t>(info.art_bytes.size());
        const bool is_7zlaf_path = fi.suffix().compare(QStringLiteral("7zlaf"), Qt::CaseInsensitive) == 0;
        if (info.art_stored_bytes == 0 && !is_7zlaf_path) {
            info.art_stored_bytes = static_cast<uint64_t>(info.art_bytes.size());
        }
        if (info.art_codec.isEmpty() && info.art_source.contains(QStringLiteral("Folder"), Qt::CaseInsensitive)) {
            info.art_codec = QStringLiteral("Folder");
        }
    }

    enrich_track_file_metrics(info, path);
    return info;
}

struct MediaController::PrimedCdStream {
    QString claimed_device;
    std::vector<uint8_t> prime_pcm;
    int32_t prime_sectors = 0;
    bool use_c2 = false;

    ~PrimedCdStream() {
        if (!claimed_device.isEmpty()) {
            release_optical_drive(claimed_device, QStringLiteral("direct CD playback"));
        }
    }
};

MediaController::MediaController(AudioQueue *queue, QObject *parent)
    : QObject(parent), queue_(queue) {
    encoder_log_ = new EncoderLogSink(this);
    eq_gains_db_.fill(0);
    last_spectrum_levels_.fill(0);
    spectrum_scratch_.reserve(8192);
    tick_timer_ = new QTimer(this);
    tick_timer_->setInterval(100);
    connect(tick_timer_, &QTimer::timeout, this, &MediaController::on_tick);
    spectrum_timer_ = new QTimer(this);
    spectrum_timer_->setInterval(16);
    spectrum_timer_->setTimerType(Qt::PreciseTimer);
    connect(spectrum_timer_, &QTimer::timeout, this, &MediaController::on_spectrum_tick);
}

void MediaController::set_spectrum_visualizer_wanted(bool wanted) {
    spectrum_visualizer_wanted_.store(wanted);
    sync_spectrum_timer_running();
}

void MediaController::sync_spectrum_timer_running() {
    if (!spectrum_timer_) return;
    if (spectrum_visualizer_wanted_.load() && playing_.load() && !paused_.load()) {
        if (!spectrum_timer_->isActive()) spectrum_timer_->start();
    } else if (spectrum_timer_->isActive()) {
        spectrum_timer_->stop();
    }
}

MediaController::~MediaController() {
    if (!shutdown()) {
        const QList<QThread *> remaining = active_threads_.values();
        active_threads_.clear();
        thread_tokens_.clear();
        for (QThread *th : remaining) {
            if (th) {
                th->disconnect();
                th->wait();
            }
        }
    }
}

bool MediaController::has_job(const QString &name) const {
    return jobs_.contains(name);
}

bool MediaController::has_any_jobs() const {
    return !jobs_.isEmpty() || !active_threads_.isEmpty();
}

void MediaController::run_job(
    const QString &name,
    std::function<void(CancellationToken &, const std::function<void(const QString &)> &, QString &err_out)> work,
    std::function<void()> on_success
) {
    if (closing_) return;
    if (jobs_.contains(name)) {
        cancel_job(name);
    }

    auto token = std::make_shared<CancellationToken>();
    auto err_holder = std::make_shared<QString>();
    auto cancelled_holder = std::make_shared<bool>(false);

    QThread *th = QThread::create([this, name, token, err_holder, cancelled_holder, work = std::move(work)]() {
        auto progress_fn = [this, name, token](const QString &msg) {
            if (token->is_cancelled()) return;
            QMetaObject::invokeMethod(this, [this, name, msg]() {
                if (closing_) return;
                /* Stop must keep "Playback stopped." — drop late DecodeTrack progress. */
                if (name == QStringLiteral("DecodeTrack") && stop_requested_.load()) return;
                emit status(msg);
            }, Qt::QueuedConnection);
        };
        try {
            if (token->is_cancelled()) {
                *cancelled_holder = true;
                return;
            }
            work(*token, progress_fn, *err_holder);
            if (token->is_cancelled()) {
                *cancelled_holder = true;
            }
        } catch (const std::exception &ex) {
            if (token->is_cancelled()) {
                *cancelled_holder = true;
            } else {
                *err_holder = QString::fromUtf8(ex.what());
            }
        }
    });
    th->setParent(this);

    active_threads_.insert(th);
    thread_tokens_.insert(th, token);
    jobs_.insert(name, ActiveJob{token, th});
    emit changed();

    QPointer<QThread> th_guard(th);
    connect(th, &QThread::finished, this, [this, name, th_key = th, th_guard, token, err_holder, cancelled_holder, on_success = std::move(on_success)]() {
        active_threads_.remove(th_key);
        thread_tokens_.remove(th_key);
        auto it = jobs_.find(name);
        if (it != jobs_.end() && it->thread == th_key) {
            jobs_.erase(it);
        }
        if (th_guard) {
            th_guard->deleteLater();
        }
        emit changed();
        if (closing_ || !th_guard) return;
        if (*cancelled_holder || token->is_cancelled()) {
            /* Keep Stop's "Playback stopped." — do not replace with cancel wording. */
            if (name == QStringLiteral("DecodeTrack") && stop_requested_.load()) return;
            if (name != QStringLiteral("DiscMonitor") && name != QStringLiteral("AutoCdLookup")) {
                emit status(QStringLiteral("Operation cancelled. Previously completed output files are retained."));
            }
            return;
        }
        if (!err_holder->isEmpty()) {
            emit job_failed(*err_holder);
            return;
        }
        if (on_success) {
            on_success();
        }
    });

    th->start();
}

void MediaController::cancel_job(const QString &name) {
    auto it = jobs_.find(name);
    if (it != jobs_.end() && it->token) {
        it->token->cancel();
    }
}

void MediaController::cancel_jobs() {
    for (auto it = jobs_.begin(); it != jobs_.end(); ++it) {
        if (it->token) it->token->cancel();
    }
    for (auto it = thread_tokens_.begin(); it != thread_tokens_.end(); ++it) {
        if (it.value()) it.value()->cancel();
    }
}

void MediaController::stop_playback_stream() {
    tick_timer_->stop();
    if (spectrum_timer_) spectrum_timer_->stop();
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
    if (!claimed_cd_device_.isEmpty()) {
        release_optical_drive(claimed_cd_device_, QStringLiteral("direct CD playback"));
        claimed_cd_device_.clear();
    }
    std::array<int, 15> zero_spec{};
    emit spectrum_updated(zero_spec);
}

void MediaController::play_index(int index) {
    if (!queue_ || index < 0 || index >= static_cast<int>(queue_->items.size())) {
        return;
    }
    stop_playback_stream();
    cancel_job(QStringLiteral("DecodeTrack"));
    stop_requested_.store(false);
    const uint64_t play_gen = playback_generation_.fetch_add(1) + 1;

    const QueueItem item = queue_->items[static_cast<size_t>(index)];
    current_index_ = index;

    if (item.is_cd_track) {
        const bool use_c2 = cd_use_c2();
        auto primed = std::make_shared<PrimedCdStream>();
        primed->use_c2 = use_c2;

        run_job(
            QStringLiteral("DecodeTrack"),
            [item, use_c2, primed](CancellationToken &cancel, const std::function<void(const QString &)> &progress, QString &err_out) {
                QString busy_by;
                if (!try_claim_optical_drive(item.cd_device, QStringLiteral("direct CD playback"), &busy_by)) {
                    err_out = QStringLiteral("Optical drive %1 is busy (%2). Stop or finish that operation first.")
                                  .arg(item.cd_device, busy_by);
                    return;
                }
                primed->claimed_device = item.cd_device;
                auto fail_release = [&](const QString &msg) {
                    if (!primed->claimed_device.isEmpty()) {
                        release_optical_drive(primed->claimed_device, QStringLiteral("direct CD playback"));
                        primed->claimed_device.clear();
                    }
                    err_out = msg;
                };

                if (cancel.is_cancelled()) {
                    fail_release(QString());
                    return;
                }
                progress(QStringLiteral("Preparing audio CD %1...").arg(item.display_name()));

                const QByteArray dev_u8 = item.cd_device.toUtf8();
                int32_t drive_st = 0;
                char derr[512]{};
                if (zlaf_cd_drive_status(dev_u8.constData(), &drive_st, derr, sizeof(derr)) != ZLAF_OK ||
                    drive_st != ZLAF_CD_STATUS_DISC_READY) {
                    fail_release(QStringLiteral("No ready audio CD in %1.").arg(item.cd_device));
                    return;
                }
                if (cancel.is_cancelled()) {
                    fail_release(QString());
                    return;
                }

                zlaf_cd_toc_t live_toc{};
                if (zlaf_cd_read_toc(dev_u8.constData(), &live_toc, derr, sizeof(derr)) != ZLAF_OK) {
                    fail_release(derr[0] ? QString::fromUtf8(derr) : QStringLiteral("Failed reading audio CD TOC."));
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
                if (!item.disc_signature.isEmpty() && check_toc.signature() != item.disc_signature) {
                    fail_release(QStringLiteral("The audio CD changed since scanning; rescan the disc before playing."));
                    return;
                }
                if (cancel.is_cancelled()) {
                    fail_release(QString());
                    return;
                }

                if (use_c2) {
                    zlaf_cd_c2_probe_t c2p{};
                    if (zlaf_cd_probe_c2(dev_u8.constData(), item.start_lba, &c2p) != ZLAF_OK || !c2p.supported) {
                        fail_release(QStringLiteral(
                            "Direct CD C2 reads unavailable: %1. No silent fallback or error concealment was used; "
                            "disable 'C2 error pointers' in Settings > Playback > CD playback if your drive or USB bridge rejects C2 reads."
                        ).arg(QString::fromUtf8(c2p.detail[0] ? c2p.detail : "drive rejected the probe")));
                        return;
                    }
                }
                if (cancel.is_cancelled()) {
                    fail_release(QString());
                    return;
                }

                /* Prime first 16 sectors off the GUI thread so drive spin-up never freezes the UI */
                const int32_t prime_cnt = std::min<int32_t>(16, std::max<int32_t>(1, item.sectors));
                std::vector<uint8_t> prime_pcm(static_cast<size_t>(prime_cnt) * ZLAF_CD_SECTOR_BYTES);
                std::vector<uint8_t> prime_c2(static_cast<size_t>(prime_cnt) * ZLAF_CD_C2_BYTES, 0);
                int rrc = zlaf_cd_read_sectors_raw(
                    dev_u8.constData(),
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
                    fail_release(QStringLiteral("Unrecoverable CD read error near LBA %1 (%2); direct CD playback stopped without error concealment.")
                                     .arg(item.start_lba)
                                     .arg(QString::fromUtf8(derr)));
                    return;
                }
                if (cancel.is_cancelled()) {
                    fail_release(QString());
                    return;
                }
                primed->prime_pcm = std::move(prime_pcm);
                primed->prime_sectors = prime_cnt;
            },
            [this, item, index, primed, play_gen]() {
                if (stop_requested_.load() || playback_generation_.load() != play_gen) {
                    if (!primed->claimed_device.isEmpty()) {
                        release_optical_drive(primed->claimed_device, QStringLiteral("direct CD playback"));
                        primed->claimed_device.clear();
                    }
                    return;
                }
                TrackMetadataInfo cd_meta;
                QString err;
                if (!start_primed_cd_stream(item, *primed, cd_meta, err)) {
                    emit job_failed(err);
                    emit changed();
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
                emit track_loaded(current_item_, current_meta_);
                emit status(QStringLiteral("Playing %1").arg(current_item_.display_name()));
                emit changed();
            }
        );
        return;
    }

    auto decoded_pcm = std::make_shared<std::vector<uint8_t>>();
    auto decoded_meta = std::make_shared<TrackMetadataInfo>();

    run_job(
        QStringLiteral("DecodeTrack"),
        [item, decoded_pcm, decoded_meta](CancellationToken &cancel, const std::function<void(const QString &)> &progress, QString &err_out) {
            progress(QStringLiteral("Decoding %1...").arg(item.display_name()));
            zlaf_decoded_audio_t dec{};
            char err[512]{};
            const QByteArray u8 = item.file_path.toUtf8();
            const int rc = zlaf_decode_any_audio_file(u8.constData(), 0, &cancel.c_flag, &dec, err, sizeof(err));
            if (rc != ZLAF_OK) {
                if (rc == ZLAF_ERR_CANCELLED || cancel.is_cancelled()) return;
                err_out = err[0] ? QString::fromUtf8(err)
                                 : QStringLiteral("Decode failed: %1").arg(QString::fromUtf8(zlaf_status_message(rc)));
                return;
            }
            decoded_meta->sample_rate = dec.info.sample_rate;
            decoded_meta->channels = dec.info.channels;
            decoded_meta->sample_width = dec.info.sample_width;
            decoded_meta->duration_sec = dec.info.duration_sec;
            decoded_meta->mode_label = QString::fromUtf8(dec.info.mode_label[0] ? dec.info.mode_label : "Audio");
            decoded_meta->encoder_generation = QString::fromUtf8(dec.info.encoder_generation).trimmed();
            decoded_meta->encoder_backend = QString::fromUtf8(dec.info.encoder_backend).trimmed();
            decoded_meta->encoder_mode = QString::fromUtf8(dec.info.encoder_mode).trimmed();
            decoded_meta->num_frames = dec.info.num_frames;
            decoded_meta->container_version_num =
                dec.info.version > 0 ? static_cast<uint32_t>(dec.info.version) : 0;
            if (dec.info.version > 0) {
                decoded_meta->container_version = QStringLiteral("v%1").arg(dec.info.version);
            }
            if (decoded_meta->encoder_generation.compare(QStringLiteral("V6"), Qt::CaseInsensitive) == 0) {
                decoded_meta->container_version = QStringLiteral("v6");
            }
            if (dec.info.sample_width > 0) {
                decoded_meta->bits_per_sample = static_cast<uint16_t>(dec.info.sample_width * 8);
            }
            decoded_meta->raw_pcm_bytes = dec.pcm_len;
            decoded_meta->tags[QStringLiteral("title")] = QFileInfo(item.file_path).completeBaseName();
            if (dec.info.tags_json && dec.info.tags_json_len > 0) {
                const QJsonDocument doc = QJsonDocument::fromJson(QByteArray(dec.info.tags_json, static_cast<qsizetype>(dec.info.tags_json_len)));
                if (doc.isObject()) {
                    const QJsonObject obj = doc.object();
                    for (auto it = obj.begin(); it != obj.end(); ++it) {
                        const QString val = it.value().toString().trimmed();
                        if (!val.isEmpty()) decoded_meta->tags[it.key()] = val;
                    }
                }
            }
            if (decoded_meta->encoder_generation.isEmpty()) {
                decoded_meta->encoder_generation = decoded_meta->tags.value(QStringLiteral("encoder_generation")).trimmed();
            }
            if (decoded_meta->encoder_backend.isEmpty()) {
                decoded_meta->encoder_backend = decoded_meta->tags.value(QStringLiteral("encoder_backend")).trimmed();
            }
            if (decoded_meta->encoder_mode.isEmpty()) {
                decoded_meta->encoder_mode = decoded_meta->tags.value(QStringLiteral("encoder_mode")).trimmed();
            }
            if (dec.info.artwork_data && dec.info.artwork_len > 0) {
                decoded_meta->art_bytes = QByteArray(reinterpret_cast<const char *>(dec.info.artwork_data), static_cast<qsizetype>(dec.info.artwork_len));
                decoded_meta->art_source = QString::fromUtf8(dec.info.artwork_source);
            }
            if (decoded_meta->art_bytes.isEmpty()) {
                resolve_sidecar_7zart_artwork(item.file_path, *decoded_meta, true);
            }
            if (decoded_meta->art_bytes.isEmpty()) {
                uint8_t *fart = nullptr;
                size_t flen = 0;
                char fsrc[64]{};
                char fmime[32]{};
                if (zlaf_find_folder_artwork(u8.constData(), &fart, &flen, fsrc, sizeof(fsrc), fmime, sizeof(fmime)) == ZLAF_OK && fart && flen > 0) {
                    decoded_meta->art_bytes = QByteArray(reinterpret_cast<const char *>(fart), static_cast<qsizetype>(flen));
                    decoded_meta->art_source = QString::fromUtf8(fsrc);
                    zlaf_free_buffer(fart);
                }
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
            emit track_loaded(current_item_, current_meta_);
            emit status(QStringLiteral("Playing %1").arg(current_item_.display_name()));
            emit changed();
        }
    );
}

bool MediaController::start_pcm_stream(const QueueItem &item, const TrackMetadataInfo &meta, std::vector<uint8_t> &&pcm) {
    stop_playback_stream();

    QString dev_key_snap;
    bool excl_snap = false;
    bool cd_bypass_snap = true;
    double vol_snap = 0.70;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        dev_key_snap = device_key_;
        excl_snap = exclusive_;
        cd_bypass_snap = cd_dsp_bypass_;
        vol_snap = volume_;
    }

    zlaf_audio_stream_config_t cfg{};
    const QByteArray hw_u8 = dev_key_snap.trimmed().toUtf8();
    cfg.device_hw_id = hw_u8.isEmpty() ? nullptr : hw_u8.constData();
    cfg.sample_rate = meta.sample_rate;
    cfg.channels = meta.channels;
    cfg.sample_width = meta.sample_width;
    cfg.exclusive_bitperfect = excl_snap ? 1 : 0;
    cfg.buffer_ms = 240;

    zlaf_audio_stream_state_t st_info{};
    char err[512]{};
    const int rc = zlaf_audio_stream_open(&cfg, &audio_stream_, &st_info, err, sizeof(err));
    if (rc != ZLAF_OK || !audio_stream_) {
        const QString msg = err[0] ? QString::fromUtf8(err)
                                   : QStringLiteral("Audio output open failed (%1)").arg(QString::fromUtf8(zlaf_status_message(rc)));
        last_output_status_ = QStringLiteral("Output error: %1").arg(msg);
        emit job_failed(msg);
        emit changed();
        return false;
    }

    const QString active_dev = st_info.active_device_name[0] ? QString::fromUtf8(st_info.active_device_name) : QStringLiteral("System default output");
    if (st_info.active_bitperfect) {
        last_output_status_ = QStringLiteral("Exclusive (bit-perfect): %1 Hz / %2-bit -> %3 (%4)")
                                  .arg(st_info.stream_sample_rate)
                                  .arg(st_info.stream_valid_bits)
                                  .arg(active_dev, QString::fromUtf8(st_info.backend_label));
    } else {
        last_output_status_ = QStringLiteral("Shared: %1 Hz -> %2 (%3; OS mixer active; not bit-perfect)")
                                  .arg(st_info.stream_sample_rate)
                                  .arg(active_dev, QString::fromUtf8(st_info.backend_label));
    }
    const bool bypass_dsp = excl_snap || (item.is_cd_track && cd_bypass_snap);
    zlaf_audio_stream_set_volume(audio_stream_, bypass_dsp ? 1.0f : static_cast<float>(vol_snap));

    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        active_pcm_ = std::move(pcm);
        active_pcm_base_frame_ = 0;
        stream_fatal_error_.clear();
    }

    played_frames_.store(0);
    seek_target_frame_.store(-1);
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
                    loop_one = (loop_mode_ == QStringLiteral("one"));
                }
                if (loop_one && total_frames > 0) {
                    cursor = 0;
                    played_frames_.store(0, std::memory_order_relaxed);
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
                                if (last_gains[b] != 0) {
                                    v = filters[b].process(c, v);
                                }
                            }
                            write_pcm_norm(dsp_buf.data() + off, sw, v);
                        }
                    }
                }
            }

            const uint8_t *write_ptr = use_eq ? dsp_buf.data() : src_ptr;
            const size_t total_chunk_bytes = chunk_frames * frame_bytes;
            size_t written_bytes = 0;
            while (written_bytes < total_chunk_bytes && !stream_abort_.load(std::memory_order_relaxed) && !paused_.load(std::memory_order_relaxed)) {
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
                if (seek_target_frame_.load(std::memory_order_relaxed) >= 0) {
                    break;
                }
            }
            cursor += (written_bytes / frame_bytes);
            played_frames_.store(cursor, std::memory_order_relaxed);
        }
    });

    tick_timer_->start();
    sync_spectrum_timer_running();
    return true;
}

bool MediaController::start_primed_cd_stream(const QueueItem &item, PrimedCdStream &primed, TrackMetadataInfo &meta_out, QString &err_out) {
    stop_playback_stream();

    QString dev_key_snap;
    bool excl_snap = false;
    bool cd_bypass_snap = true;
    double vol_snap = 0.70;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        dev_key_snap = device_key_;
        excl_snap = exclusive_;
        cd_bypass_snap = cd_dsp_bypass_;
        vol_snap = volume_;
    }

    zlaf_audio_stream_config_t cfg{};
    const QByteArray hw_u8 = dev_key_snap.trimmed().toUtf8();
    cfg.device_hw_id = hw_u8.isEmpty() ? nullptr : hw_u8.constData();
    cfg.sample_rate = 44100;
    cfg.channels = 2;
    cfg.sample_width = 2;
    cfg.exclusive_bitperfect = excl_snap ? 1 : 0;
    cfg.buffer_ms = 320;

    zlaf_audio_stream_state_t st_info{};
    char aerr[512]{};
    if (zlaf_audio_stream_open(&cfg, &audio_stream_, &st_info, aerr, sizeof(aerr)) != ZLAF_OK || !audio_stream_) {
        err_out = aerr[0] ? QString::fromUtf8(aerr) : QStringLiteral("Failed opening audio endpoint for CD playback.");
        return false;
    }

    /* Transfer optical drive claim ownership from PrimedCdStream RAII holder to MediaController */
    claimed_cd_device_ = primed.claimed_device;
    primed.claimed_device.clear();

    const QString active_dev = st_info.active_device_name[0] ? QString::fromUtf8(st_info.active_device_name) : QStringLiteral("System default output");
    if (st_info.active_bitperfect) {
        last_output_status_ = QStringLiteral("Exclusive (bit-perfect): 44100 Hz / 16-bit -> %1 (%2)")
                                  .arg(active_dev, QString::fromUtf8(st_info.backend_label));
    } else {
        last_output_status_ = QStringLiteral("Shared: 44100 Hz -> %1 (%2; OS mixer active; not bit-perfect)")
                                  .arg(active_dev, QString::fromUtf8(st_info.backend_label));
    }
    const bool bypass_dsp = excl_snap || cd_bypass_snap;
    zlaf_audio_stream_set_volume(audio_stream_, bypass_dsp ? 1.0f : static_cast<float>(vol_snap));

    const bool use_c2 = primed.use_c2;
    meta_out.sample_rate = 44100;
    meta_out.channels = 2;
    meta_out.sample_width = 2;
    meta_out.duration_sec = static_cast<double>(item.sectors) / 75.0;
    meta_out.mode_label = use_c2 ? QStringLiteral("Audio CD (16-bit C2)") : QStringLiteral("Audio CD (16-bit)");
    meta_out.tags[QStringLiteral("title")] = item.title.isEmpty()
                                                 ? QStringLiteral("Track %1").arg(item.track_number, 2, 10, QLatin1Char('0'))
                                                 : item.title;
    meta_out.tags[QStringLiteral("artist")] = item.artist;
    meta_out.tags[QStringLiteral("album")] = item.album;
    meta_out.tags[QStringLiteral("year")] = item.year;
    meta_out.art_bytes = item.art_bytes;

    std::vector<uint8_t> initial_pcm = std::move(primed.prime_pcm);
    const int32_t initial_sectors = primed.prime_sectors;
    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        active_pcm_ = initial_pcm;
        active_pcm_base_frame_ = 0;
        stream_fatal_error_.clear();
    }

    played_frames_.store(0);
    seek_target_frame_.store(-1);
    stream_abort_.store(false);
    stream_eof_.store(false);
    playing_.store(true);
    paused_.store(false);

    const QByteArray dev_u8 = item.cd_device.toUtf8();
    const int32_t start_lba = item.start_lba;
    const int32_t total_sectors = item.sectors;

    feeder_thread_ = std::jthread([this, dev_u8, start_lba, total_sectors, use_c2, initial_pcm = std::move(initial_pcm), initial_sectors]() mutable {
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
                    loop_one = (loop_mode_ == QStringLiteral("one"));
                }
                if (loop_one && total_sectors > 0) {
                    cursor_frame = 0;
                    played_frames_.store(0, std::memory_order_relaxed);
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
                std::fill(c2_buf.begin(), c2_buf.begin() + static_cast<size_t>(take_sec) * ZLAF_CD_C2_BYTES, 0);
                int rc = zlaf_cd_read_sectors_raw(
                    dev_u8.constData(),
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
            {
                std::lock_guard<std::mutex> lk(pcm_mutex_);
                active_pcm_.assign(sec_buf.data(), sec_buf.data() + chunk_bytes);
                active_pcm_base_frame_ = cursor_frame;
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
                const size_t chunk_frames = chunk_bytes / 4;
                if (dsp_buf.size() < chunk_bytes) dsp_buf.resize(chunk_bytes);
                for (size_t f = 0; f < chunk_frames; ++f) {
                    for (uint16_t c = 0; c < 2; ++c) {
                        const size_t off = (f * 2 + c) * 2;
                        double v = read_pcm_norm(sec_buf.data() + off, 2);
                        for (size_t b = 0; b < 10; ++b) {
                            if (last_gains[b] != 0) {
                                v = filters[b].process(c, v);
                            }
                        }
                        write_pcm_norm(dsp_buf.data() + off, 2, v);
                    }
                }
                write_ptr = dsp_buf.data();
            }

            size_t written_bytes = 0;
            while (written_bytes < chunk_bytes && !stream_abort_.load(std::memory_order_relaxed) && !paused_.load(std::memory_order_relaxed)) {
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

    tick_timer_->start();
    sync_spectrum_timer_running();
    return true;
}

void MediaController::toggle_play_pause() {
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
        zlaf_audio_stream_set_paused(audio_stream_, 0);
        emit status(QStringLiteral("Resumed %1").arg(current_item_.display_name()));
    } else {
        paused_.store(true);
        playing_.store(false);
        zlaf_audio_stream_set_paused(audio_stream_, 1);
        emit status(QStringLiteral("Paused %1").arg(current_item_.display_name()));
    }
    sync_spectrum_timer_running();
    emit changed();
}

void MediaController::stop() {
    const bool was_active = (audio_stream_ != nullptr) || has_job(QStringLiteral("DecodeTrack"));
    stop_requested_.store(true);
    playback_generation_.fetch_add(1);
    cancel_job(QStringLiteral("DecodeTrack"));
    stop_playback_stream();
    played_frames_.store(0);
    /* Always clear status for play or decode-only Stop; generation/stop_requested
     * keep late DecodeTrack finished/progress handlers from emitting "Playing …". */
    if (was_active) {
        emit status(QStringLiteral("Playback stopped."));
    }
    emit changed();
}

int MediaController::choose_next_index(int delta, bool auto_advance) const {
    if (!queue_ || queue_->items.empty()) return -1;
    const int n = static_cast<int>(queue_->items.size());
    bool shuf = false;
    QString lmode;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        shuf = shuffle_;
        lmode = loop_mode_;
    }
    if (shuf && n > 1) {
        int pick = current_index_;
        for (int tries = 0; tries < 8 && pick == current_index_; ++tries) {
            pick = QRandomGenerator::global()->bounded(n);
        }
        return pick;
    }
    int next = (current_index_ < 0) ? 0 : (current_index_ + delta);
    if (next >= 0 && next < n) return next;
    if (lmode == QStringLiteral("all") || !auto_advance) {
        if (lmode == QStringLiteral("all")) {
            return ((next % n) + n) % n;
        }
    }
    return -1;
}

void MediaController::skip(int delta) {
    const int next = choose_next_index(delta, false);
    if (next >= 0) {
        play_index(next);
    }
}

void MediaController::seek_seconds(int seconds) {
    if (!audio_stream_ || current_meta_.sample_rate == 0) return;
    const uint64_t target = static_cast<uint64_t>(std::max(0, seconds)) * current_meta_.sample_rate;
    seek_target_frame_.store(static_cast<int64_t>(target));
    played_frames_.store(target);
    emit changed();
}

void MediaController::set_volume_percent(int pct) {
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
    emit changed();
}

void MediaController::toggle_shuffle() {
    bool shuf = false;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        shuffle_ = !shuffle_;
        shuf = shuffle_;
    }
    emit status(shuf ? QStringLiteral("Shuffle enabled.") : QStringLiteral("Shuffle disabled."));
    emit changed();
}

void MediaController::cycle_loop_mode() {
    QString lmode;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        if (loop_mode_ == QStringLiteral("off")) loop_mode_ = QStringLiteral("all");
        else if (loop_mode_ == QStringLiteral("all")) loop_mode_ = QStringLiteral("one");
        else loop_mode_ = QStringLiteral("off");
        lmode = loop_mode_;
    }
    emit status(QStringLiteral("Loop mode: %1").arg(lmode));
    emit changed();
}

void MediaController::set_output_Routing(const QString &device_key, const QString &device_label, bool exclusive) {
    bool changed_route = false;
    QString disp;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        changed_route = (device_key_ != device_key) || (exclusive_ != exclusive);
        device_key_ = device_key;
        device_label_ = device_label;
        exclusive_ = exclusive;
        disp = device_label_.trimmed().isEmpty() ? QStringLiteral("System default output") : device_label_;
    }

    if (!audio_stream_) {
        if (exclusive) {
            last_output_status_ = QStringLiteral("Configured exclusive bit-perfect -> %1 (opens on playback; no shared fallback)").arg(disp);
        } else {
            last_output_status_ = QStringLiteral("Shared: %1 (OS mixer active; not bit-perfect)").arg(disp);
        }
    }
    if (changed_route && audio_stream_ && has_current_ && current_index_ >= 0) {
        play_index(current_index_);
    } else {
        emit changed();
    }
}

void MediaController::set_equalizer(bool enabled, const std::array<int, 10> &gains_db) {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    eq_enabled_ = enabled;
    eq_gains_db_ = gains_db;
}

void MediaController::set_cd_playback_options(bool use_c2, bool dsp_bypass) {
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
    emit changed();
}

bool MediaController::uses_cd_device(const QString &device) const {
    if (device.isEmpty()) return false;
    const QString norm = normalize_optical_device_id(device);
    if (!claimed_cd_device_.isEmpty() && normalize_optical_device_id(claimed_cd_device_) == norm) {
        return true;
    }
    return audio_stream_ != nullptr &&
           current_item_.is_cd_track &&
           normalize_optical_device_id(current_item_.cd_device) == norm;
}

void MediaController::release_cd_device(const QString &device) {
    if (uses_cd_device(device)) {
        stop();
    }
}

void MediaController::queue_changed() {
    if (!queue_ || queue_->items.empty()) {
        if (audio_stream_) stop();
        has_current_ = false;
        current_index_ = -1;
    } else if (has_current_) {
        current_index_ = queue_->index_of_identity(current_item_.identity());
    }
    emit changed();
}

double MediaController::position_seconds() const {
    if (current_meta_.sample_rate == 0) return 0.0;
    return std::min(
        current_meta_.duration_sec,
        static_cast<double>(played_frames_.load()) / static_cast<double>(current_meta_.sample_rate)
    );
}

void MediaController::on_tick() {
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
        emit job_failed(QString::fromUtf8(fatal.c_str()));
        emit changed();
        return;
    }

    if (stream_eof_.load()) {
        stop_playback_stream();
        const int next = choose_next_index(1, true);
        if (next >= 0) {
            play_index(next);
        } else {
            played_frames_.store(0);
            emit status(QStringLiteral("Playback finished."));
            emit changed();
        }
        return;
    }

    emit changed();
}

void MediaController::on_spectrum_tick() {
    if (!spectrum_visualizer_wanted_.load() || !playing_.load() || paused_.load()) return;
    if (current_meta_.sample_rate < 40 || current_meta_.channels == 0 || current_meta_.sample_width == 0) return;

    const uint16_t ch = current_meta_.channels;
    const uint16_t sw = current_meta_.sample_width;
    const size_t frame_bytes = static_cast<size_t>(ch) * sw;
    size_t win_frames = 0;
    uint32_t sample_rate = current_meta_.sample_rate;
    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        const size_t total_f = frame_bytes ? active_pcm_.size() / frame_bytes : 0;
        if (total_f < 64) return;
        sample_rate = current_meta_.sample_rate;
        const int sr_scale = std::max(
            1, static_cast<int>(std::lround(static_cast<double>(sample_rate) / 48000.0)));
        win_frames = static_cast<size_t>(4096) * static_cast<size_t>(sr_scale);
        const uint64_t global_playhead = played_frames_.load();
        const size_t playhead_f = (global_playhead > active_pcm_base_frame_)
            ? static_cast<size_t>(global_playhead - active_pcm_base_frame_)
            : 0;
        const size_t half_n = win_frames / 2;
        const ptrdiff_t ideal_start = static_cast<ptrdiff_t>(playhead_f) - static_cast<ptrdiff_t>(half_n);

        const size_t scratch_samples = win_frames * ch;
        if (spectrum_scratch_.size() < scratch_samples) {
            spectrum_scratch_.resize(scratch_samples);
        }
        std::fill(spectrum_scratch_.begin(), spectrum_scratch_.begin() + scratch_samples, 0.0f);

        /* Clamp start into [0, total_f]; never subtract when file_start >= total_f (size_t underflow / OOB). */
        const size_t file_start = ideal_start < 0 ? 0 : std::min(static_cast<size_t>(ideal_start), total_f);
        const size_t scratch_off = ideal_start < 0 ? static_cast<size_t>(-ideal_start) : 0;
        const size_t max_copy = (scratch_off < win_frames) ? (win_frames - scratch_off) : 0;
        const size_t available = total_f - file_start;
        const size_t file_frames = std::min(max_copy, available);
        if (file_frames > 0) {
            const uint8_t *base = active_pcm_.data() + file_start * frame_bytes;
            for (size_t t = 0; t < file_frames; ++t) {
                const uint8_t *row = base + t * frame_bytes;
                float *dst = spectrum_scratch_.data() + (scratch_off + t) * ch;
                for (uint16_t c = 0; c < ch; ++c) {
                    dst[c] = static_cast<float>(read_pcm_norm(row + static_cast<size_t>(c) * sw, sw));
                }
            }
        }
    }

    int32_t raw_levels[ZLAF_SPECTRUM_BANDS]{};
    if (zlaf_compute_spectrum_levels(spectrum_scratch_.data(), win_frames, ch, sample_rate, -72.0, raw_levels) != ZLAF_OK) {
        return;
    }
    std::array<int, 15> arr{};
    bool changed_levels = false;
    for (size_t i = 0; i < 15; ++i) {
        const int v = std::clamp<int>(raw_levels[i], 0, 100);
        /* Light ballistics: attack fast, decay slower to avoid flicker without extra paint load. */
        const int prev = last_spectrum_levels_[i];
        const int next = (v >= prev) ? v : prev - std::max(1, (prev - v + 2) / 3);
        arr[i] = next;
        if (next != prev) changed_levels = true;
    }
    if (!changed_levels) return;
    last_spectrum_levels_ = arr;
    emit spectrum_updated(arr);
}

bool MediaController::shutdown() {
    closing_ = true;
    stop_playback_stream();
    cancel_jobs();

    bool all_stopped = true;
    const QList<QThread *> active = active_threads_.values();
    for (QThread *th : active) {
        if (!th) {
            active_threads_.remove(th);
            thread_tokens_.remove(th);
            continue;
        }
        if (th->isRunning() && !th->wait(5000)) {
            all_stopped = false;
            continue;
        }
        th->disconnect();
        active_threads_.remove(th);
        thread_tokens_.remove(th);
        for (auto it = jobs_.begin(); it != jobs_.end();) {
            if (it->thread == th) {
                it = jobs_.erase(it);
            } else {
                ++it;
            }
        }
        th->deleteLater();
    }
    if (all_stopped) {
        jobs_.clear();
    } else {
        closing_ = false;
        emit changed();
    }
    return all_stopped;
}

AudioDeviceMonitor::AudioDeviceMonitor(QSettings *settings, QObject *parent)
    : QObject(parent), settings_(settings) {
    if (settings_) {
        const QString saved = settings_->value(QStringLiteral("playback/known_output_devices")).toString();
        if (!saved.isEmpty()) {
            const QJsonDocument doc = QJsonDocument::fromJson(saved.toUtf8());
            if (doc.isArray()) {
                for (const QJsonValue &v : doc.array()) {
                    const QString k = v.toString();
                    if (!k.isEmpty()) known_keys_.push_back(k);
                }
                initialized_baseline_ = !known_keys_.isEmpty();
            }
        }
    }
    timer_ = new QTimer(this);
    timer_->setInterval(6000);
    connect(timer_, &QTimer::timeout, this, &AudioDeviceMonitor::rescan_now);
}

AudioDeviceMonitor::~AudioDeviceMonitor() {
    if (!stop() && worker_) {
        QThread *w = worker_;
        worker_ = nullptr;
        w->disconnect();
        w->wait();
    }
}

void AudioDeviceMonitor::start() {
    stopping_ = false;
    QTimer::singleShot(0, this, &AudioDeviceMonitor::rescan_now);
    timer_->start();
}

void AudioDeviceMonitor::rescan_now() {
    if (stopping_ || worker_ != nullptr) return;
    auto holder = std::make_shared<std::vector<AudioEndpointChoice>>();
    QThread *th = QThread::create([holder]() {
        *holder = enumerate_audio_endpoints();
    });
    th->setParent(this);
    worker_ = th;
    QPointer<QThread> th_guard(th);
    connect(th, &QThread::finished, this, [this, th_key = th, th_guard, holder]() {
        if (worker_ == th_key) worker_ = nullptr;
        if (th_guard) th_guard->deleteLater();
        if (stopping_ || !th_guard) {
            if (stopping_) emit stopped();
            return;
        }

        const auto &devs = *holder;
        emit inventory_changed(devs);

        QStringList current_keys;
        std::vector<AudioEndpointChoice> newly_added;
        for (const auto &d : devs) {
            if (d.key.isEmpty()) continue;
            current_keys.push_back(d.key);
            if (initialized_baseline_ && !known_keys_.contains(d.key)) {
                newly_added.push_back(d);
            }
        }
        known_keys_ = current_keys;
        initialized_baseline_ = true;
        if (settings_) {
            QJsonArray arr;
            for (const QString &k : known_keys_) arr.append(k);
            settings_->setValue(
                QStringLiteral("playback/known_output_devices"),
                QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact))
            );
        }
        for (const auto &added : newly_added) {
            emit device_added(added);
        }
    });
    th->start();
}

bool AudioDeviceMonitor::stop() {
    stopping_ = true;
    timer_->stop();
    if (worker_) {
        if (worker_->isRunning() && !worker_->wait(5000)) {
            stopping_ = false;
            timer_->start();
            return false;
        }
        QThread *w = worker_;
        worker_ = nullptr;
        w->disconnect();
        w->deleteLater();
    }
    return true;
}

} // namespace zlaf::qt
