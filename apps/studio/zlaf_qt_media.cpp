#include "zlaf_qt_media.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>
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
        int64_t q = std::clamp(static_cast<int64_t>(std::llround(cl * 2147483648.0)), -2147483648LL, 2147483647LL);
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

void set_active_studio_settings(QSettings *settings) {
    g_active_studio_settings = settings;
}

QString default_output_folder(QSettings *settings) {
    QSettings *eff = settings ? settings : g_active_studio_settings;
    if (eff) {
        const QString cfg = eff->value(QStringLiteral("setup/default_output_dir")).toString().trimmed();
        if (is_valid_absolute_output_path(cfg)) {
            return QDir::toNativeSeparators(QDir::cleanPath(cfg));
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

void apply_windows_installer_initial_defaults(QSettings &settings) {
#ifdef _WIN32
    bool changed = false;
    if (!settings.contains(QStringLiteral("appearance/theme"))) {
        const QString theme = read_windows_installer_reg_string(L"DefaultColorTheme").toLower();
        if (theme == QStringLiteral("system") || theme == QStringLiteral("dark") || theme == QStringLiteral("light")) {
            settings.setValue(QStringLiteral("appearance/theme"), theme);
            changed = true;
        }
    }
    if (!settings.contains(QStringLiteral("conversion/encoder_backend"))) {
        const QString enc = read_windows_installer_reg_string(L"DefaultEncoderMode");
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
        const QString cd_auto = read_windows_installer_reg_string(L"DefaultCdAutoLoad");
        if (cd_auto == QStringLiteral("0") || cd_auto == QStringLiteral("1")) {
            settings.setValue(QStringLiteral("placeholders/cd_auto_load_var"), cd_auto == QStringLiteral("1"));
            changed = true;
        }
    }
    if (!settings.contains(QStringLiteral("cd/auto_online_metadata"))) {
        const QString online_art = read_windows_installer_reg_string(L"DefaultOnlineArt");
        if (online_art == QStringLiteral("0") || online_art == QStringLiteral("1")) {
            settings.setValue(QStringLiteral("cd/auto_online_metadata"), online_art == QStringLiteral("1"));
            changed = true;
        }
    }
    if (changed) {
        settings.sync();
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

const std::vector<EncoderBackendSpec> &encoder_backend_specs() {
    static const std::vector<EncoderBackendSpec> kSpecs = {
        {
            QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD),
            QString::fromLatin1(ZLAF_LABEL_V6_STANDARD),
            QStringLiteral("V6 Standard (8T)"),
            QStringLiteral(
                "Parallel V6 .7ZLAF v5 encoder targeting up to 8 logical worker threads "
                "(prefers bundled HWI logical thread count with OS fallback), clamped by OS CPU affinity "
                "and available RAM safety limits with zero nested BLAS oversubscription. Concurrency target, not guaranteed CPU %."
            ),
            false
        },
        {
            QString::fromLatin1(ZLAF_BACKEND_V6_POTATO),
            QString::fromLatin1(ZLAF_LABEL_V6_POTATO),
            QStringLiteral("V6 Potato (1T)"),
            QStringLiteral(
                "Single-thread V6 .7ZLAF v5 encoder retaining the Low-End Compatible single-worker algorithm "
                "(1 worker, zero subprocesses, 256K-frame source decode chunks, baseline CPU Cholesky LPC + grouped Sign-LMS, "
                "calibrated Rice partitioning, and bounded 4-8 MiB LZMA2 dictionaries; never routes to classic). "
                "Produces bit-exact .7ZLAF v5 files readable by all v5 decoders."
            ),
            false
        },
        {
            QString::fromLatin1(ZLAF_BACKEND_V6_HIGH),
            QString::fromLatin1(ZLAF_LABEL_V6_HIGH),
            QStringLiteral("V6 High (1/2 CPU)"),
            QStringLiteral(
                "Parallel V6 .7ZLAF v5 encoder targeting half of detected logical CPU threads "
                "(minimum 1; prefers bundled HWI logical thread count with OS fallback), clamped by OS CPU affinity "
                "and available RAM with zero nested BLAS oversubscription. Concurrency target, not guaranteed CPU %."
            ),
            false
        },
        {
            QString::fromLatin1(ZLAF_BACKEND_V6_EXPERIMENTAL),
            QString::fromLatin1(ZLAF_LABEL_V6_EXPERIMENTAL),
            QStringLiteral("V6 Experimental (ALL)"),
            QStringLiteral(
                "Parallel V6 .7ZLAF v5 encoder targeting all detected logical CPU threads "
                "(prefers bundled HWI logical thread count with OS fallback), clamped by OS CPU affinity "
                "and available RAM safety limits with zero nested BLAS oversubscription. Concurrency target, not guaranteed CPU %."
            ),
            false
        },
        {
            QString::fromLatin1(ZLAF_BACKEND_CLASSIC),
            QString::fromLatin1(ZLAF_LABEL_CLASSIC),
            QStringLiteral("Standard v5"),
            QStringLiteral(
                "Classic .7ZLAF v5 encoder using multi-core worker pools and parallel LZMA2 stream racing across CPU cores "
                "(supports Fast/Aggressive/Insane compression profile selection)."
            ),
            true
        }
    };
    return kSpecs;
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
        const QByteArray bytes = https_get_bytes(u, 10000);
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

std::vector<OnlineMetadataCandidate> search_online_metadata(
    const QString &query,
    const QString &mode,
    const QString &provider,
    const CdDiscToc *toc,
    CancellationToken &cancel,
    const std::function<void(const QString &)> &progress
) {
    std::vector<OnlineMetadataCandidate> results;
    const QString prov = provider.trimmed().toLower();
    const QString q = query.trimmed();
    const bool is_album_entity = (mode == QStringLiteral("batch") || mode == QStringLiteral("album") || mode == QStringLiteral("cd"));

    if ((prov == QStringLiteral("cd_toc") || prov == QStringLiteral("cd_all")) && toc && !toc->tracks.empty()) {
        auto mb = lookup_cd_disc_online(*toc, cancel, progress);
        if (!mb.album.isEmpty() || !mb.artist.isEmpty()) {
            results.push_back(std::move(mb));
        }
    }

    if ((prov == QStringLiteral("itunes") || prov == QStringLiteral("cd_all")) && !q.isEmpty() && !cancel.is_cancelled()) {
        if (progress) {
            progress(QStringLiteral("Searching iTunes (%1) for '%2'...").arg(is_album_entity ? QStringLiteral("album") : QStringLiteral("song"), q));
        }
        QUrl url(QStringLiteral("https://itunes.apple.com/search"));
        QUrlQuery uq;
        uq.addQueryItem(QStringLiteral("term"), q);
        uq.addQueryItem(QStringLiteral("media"), QStringLiteral("music"));
        uq.addQueryItem(QStringLiteral("entity"), is_album_entity ? QStringLiteral("album") : QStringLiteral("song"));
        uq.addQueryItem(QStringLiteral("limit"), QStringLiteral("12"));
        url.setQuery(uq);
        QString err;
        const QByteArray raw = https_get_bytes(url.toString(QUrl::FullyEncoded), 10000, &err);
        if (raw.isEmpty() && prov == QStringLiteral("itunes") && !err.isEmpty()) {
            throw std::runtime_error(err.toStdString());
        }
        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (doc.isObject()) {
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
                QString art100 = obj.value(QStringLiteral("artworkUrl100")).toString().trimmed();
                if (!art100.isEmpty()) {
                    QString hi = art100;
                    hi.replace(QStringLiteral("100x100bb"), QStringLiteral("1200x1200bb"));
                    QString mid = art100;
                    mid.replace(QStringLiteral("100x100bb"), QStringLiteral("600x600bb"));
                    c.art_urls << hi << mid << art100;
                }
                if (!c.artist.isEmpty() || !c.album.isEmpty() || !c.title.isEmpty()) {
                    results.push_back(std::move(c));
                }
            }
        }
    }

    if (prov == QStringLiteral("musicbrainz") && !q.isEmpty() && !cancel.is_cancelled()) {
        if (progress) progress(QStringLiteral("Searching MusicBrainz for '%1'...").arg(q));
        QUrl url(is_album_entity
                     ? QStringLiteral("https://musicbrainz.org/ws/2/release/")
                     : QStringLiteral("https://musicbrainz.org/ws/2/recording/"));
        QUrlQuery uq;
        uq.addQueryItem(QStringLiteral("query"), q);
        uq.addQueryItem(QStringLiteral("limit"), QStringLiteral("10"));
        uq.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
        url.setQuery(uq);
        QString err;
        const QByteArray raw = https_get_bytes(url.toString(QUrl::FullyEncoded), 12000, &err);
        if (raw.isEmpty() && !err.isEmpty()) {
            throw std::runtime_error(err.toStdString());
        }
        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (doc.isObject()) {
            const QJsonArray arr = doc.object()
                                       .value(is_album_entity ? QStringLiteral("releases") : QStringLiteral("recordings"))
                                       .toArray();
            for (const QJsonValue &val : arr) {
                const QJsonObject obj = val.toObject();
                OnlineMetadataCandidate c;
                c.source = QStringLiteral("MusicBrainz");
                const QJsonArray credits = obj.value(QStringLiteral("artist-credit")).toArray();
                if (!credits.isEmpty()) {
                    c.artist = credits.first().toObject().value(QStringLiteral("name")).toString().trimmed();
                }
                if (is_album_entity) {
                    c.album = obj.value(QStringLiteral("title")).toString().trimmed();
                    c.title = c.album;
                    const QString d = obj.value(QStringLiteral("date")).toString().trimmed();
                    if (d.size() >= 4) c.year = d.left(4);
                    const QString rid = obj.value(QStringLiteral("id")).toString().trimmed();
                    if (!rid.isEmpty()) {
                        c.art_urls << QStringLiteral("https://coverartarchive.org/release/%1/front").arg(rid);
                    }
                } else {
                    c.title = obj.value(QStringLiteral("title")).toString().trimmed();
                    const QJsonArray rels = obj.value(QStringLiteral("releases")).toArray();
                    if (!rels.isEmpty()) {
                        const QJsonObject r0 = rels.first().toObject();
                        c.album = r0.value(QStringLiteral("title")).toString().trimmed();
                        const QString d = r0.value(QStringLiteral("date")).toString().trimmed();
                        if (d.size() >= 4) c.year = d.left(4);
                        const QString rid = r0.value(QStringLiteral("id")).toString().trimmed();
                        if (!rid.isEmpty()) {
                            c.art_urls << QStringLiteral("https://coverartarchive.org/release/%1/front").arg(rid);
                        }
                    }
                }
                if (!c.artist.isEmpty() || !c.album.isEmpty() || !c.title.isEmpty()) {
                    results.push_back(std::move(c));
                }
            }
        }
    }

    return results;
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
            info.duration_sec = mt.duration_sec;
            if (mt.artwork_data && mt.artwork_len > 0) {
                info.art_bytes = QByteArray(reinterpret_cast<const char *>(mt.artwork_data), static_cast<qsizetype>(mt.artwork_len));
                info.art_source = QString::fromUtf8(mt.artwork_source[0] ? mt.artwork_source : "Embedded");
            }
            zlaf_free_media_tags(&mt);
        }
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
    return info;
}

MediaController::MediaController(AudioQueue *queue, QObject *parent)
    : QObject(parent), queue_(queue) {
    eq_gains_db_.fill(0);
    tick_timer_ = new QTimer(this);
    tick_timer_->setInterval(45);
    connect(tick_timer_, &QTimer::timeout, this, &MediaController::on_tick);
}

MediaController::~MediaController() {
    shutdown();
}

bool MediaController::has_job(const QString &name) const {
    return jobs_.contains(name);
}

bool MediaController::has_any_jobs() const {
    return !jobs_.isEmpty();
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

    QThread *th = QThread::create([this, token, err_holder, cancelled_holder, work = std::move(work)]() {
        auto progress_fn = [this, token](const QString &msg) {
            if (token->is_cancelled()) return;
            QMetaObject::invokeMethod(this, [this, msg]() {
                if (!closing_) emit status(msg);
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

    jobs_.insert(name, ActiveJob{token, th});
    emit changed();

    connect(th, &QThread::finished, this, [this, name, th, token, err_holder, cancelled_holder, on_success = std::move(on_success)]() {
        auto it = jobs_.find(name);
        if (it != jobs_.end() && it->thread == th) {
            jobs_.erase(it);
        }
        th->deleteLater();
        emit changed();
        if (closing_) return;
        if (*cancelled_holder || token->is_cancelled()) {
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
}

void MediaController::stop_playback_stream() {
    tick_timer_->stop();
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

    const QueueItem item = queue_->items[static_cast<size_t>(index)];
    current_index_ = index;

    if (item.is_cd_track) {
        TrackMetadataInfo cd_meta;
        QString err;
        if (!start_direct_cd_stream(item, cd_meta, err)) {
            emit job_failed(err);
            emit changed();
            return;
        }
        has_current_ = true;
        current_item_ = item;
        current_meta_ = cd_meta;
        emit track_loaded(current_item_, current_meta_);
        emit status(QStringLiteral("Playing %1").arg(current_item_.display_name()));
        emit changed();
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
            if (dec.info.artwork_data && dec.info.artwork_len > 0) {
                decoded_meta->art_bytes = QByteArray(reinterpret_cast<const char *>(dec.info.artwork_data), static_cast<qsizetype>(dec.info.artwork_len));
                decoded_meta->art_source = QString::fromUtf8(dec.info.artwork_source);
            }
            decoded_pcm->assign(dec.pcm_data, dec.pcm_data + dec.pcm_len);
            zlaf_free_decoded_audio(&dec);
        },
        [this, item, index, decoded_pcm, decoded_meta]() {
            if (!start_pcm_stream(item, *decoded_meta, std::move(*decoded_pcm))) {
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

    zlaf_audio_stream_config_t cfg{};
    const QByteArray hw_u8 = device_key_.trimmed().toUtf8();
    cfg.device_hw_id = hw_u8.isEmpty() ? nullptr : hw_u8.constData();
    cfg.sample_rate = meta.sample_rate;
    cfg.channels = meta.channels;
    cfg.sample_width = meta.sample_width;
    cfg.exclusive_bitperfect = exclusive_ ? 1 : 0;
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
    const bool bypass_dsp = exclusive_ || (item.is_cd_track && cd_dsp_bypass_);
    zlaf_audio_stream_set_volume(audio_stream_, bypass_dsp ? 1.0f : static_cast<float>(volume_));

    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        active_pcm_ = std::move(pcm);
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
                if (loop_mode_ == QStringLiteral("one") && total_frames > 0) {
                    cursor = 0;
                    played_frames_.store(0, std::memory_order_relaxed);
                    for (auto &f : filters) f.reset_state();
                    continue;
                }
                stream_eof_.store(true);
                break;
            }

            const size_t chunk_frames = static_cast<size_t>(std::min<uint64_t>(2048, total_frames - cursor));
            const bool bypass = exclusive_ || (is_cd && cd_dsp_bypass_);
            bool use_eq = !bypass && eq_enabled_;
            if (use_eq) {
                bool any_nz = false;
                for (int g : eq_gains_db_) {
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
                    if (eq_gains_db_ != last_gains) {
                        last_gains = eq_gains_db_;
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
                    std::lock_guard<std::mutex> lk(pcm_mutex_);
                    stream_fatal_error_ = "Hardware audio stream reported a device error; playback stopped without fallback.";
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
    return true;
}

bool MediaController::start_direct_cd_stream(const QueueItem &item, TrackMetadataInfo &meta_out, QString &err_out) {
    QString busy_by;
    if (!try_claim_optical_drive(item.cd_device, QStringLiteral("direct CD playback"), &busy_by)) {
        err_out = QStringLiteral("Optical drive %1 is busy (%2). Stop or finish that operation first.")
                      .arg(item.cd_device, busy_by);
        return false;
    }

    const QByteArray dev_u8 = item.cd_device.toUtf8();
    int32_t drive_st = 0;
    char derr[512]{};
    if (zlaf_cd_drive_status(dev_u8.constData(), &drive_st, derr, sizeof(derr)) != ZLAF_OK ||
        drive_st != ZLAF_CD_STATUS_DISC_READY) {
        release_optical_drive(item.cd_device, QStringLiteral("direct CD playback"));
        err_out = QStringLiteral("No ready audio CD in %1.").arg(item.cd_device);
        return false;
    }

    zlaf_cd_toc_t live_toc{};
    if (zlaf_cd_read_toc(dev_u8.constData(), &live_toc, derr, sizeof(derr)) != ZLAF_OK) {
        release_optical_drive(item.cd_device, QStringLiteral("direct CD playback"));
        err_out = derr[0] ? QString::fromUtf8(derr) : QStringLiteral("Failed reading audio CD TOC.");
        return false;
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
        release_optical_drive(item.cd_device, QStringLiteral("direct CD playback"));
        err_out = QStringLiteral("The audio CD changed since scanning; rescan the disc before playing.");
        return false;
    }

    zlaf_cd_c2_probe_t c2p{};
    if (cd_use_c2_) {
        if (zlaf_cd_probe_c2(dev_u8.constData(), item.start_lba, &c2p) != ZLAF_OK || !c2p.supported) {
            release_optical_drive(item.cd_device, QStringLiteral("direct CD playback"));
            err_out = QStringLiteral(
                "Direct CD C2 reads unavailable: %1. No silent fallback or error concealment was used; "
                "disable 'C2 error pointers' in Settings > Playback > CD playback if your drive or USB bridge rejects C2 reads."
            ).arg(QString::fromUtf8(c2p.detail[0] ? c2p.detail : "drive rejected the probe"));
            return false;
        }
    }

    /* Prime first 16 sectors synchronously so any read error fails before starting stream */
    const int32_t prime_cnt = std::min<int32_t>(16, std::max<int32_t>(1, item.sectors));
    std::vector<uint8_t> prime_pcm(static_cast<size_t>(prime_cnt) * ZLAF_CD_SECTOR_BYTES);
    std::vector<uint8_t> prime_c2(static_cast<size_t>(prime_cnt) * ZLAF_CD_C2_BYTES, 0);
    int rrc = zlaf_cd_read_sectors_raw(
        dev_u8.constData(),
        item.start_lba,
        prime_cnt,
        cd_use_c2_ ? 1 : 0,
        prime_pcm.data(),
        cd_use_c2_ ? prime_c2.data() : nullptr,
        derr,
        sizeof(derr)
    );
    if (rrc == ZLAF_OK && cd_use_c2_) {
        for (uint8_t b : prime_c2) {
            if (b != 0) {
                rrc = ZLAF_ERR_IO;
                std::snprintf(derr, sizeof(derr), "C2 error pointer flagged on initial CD sector read");
                break;
            }
        }
    }
    if (rrc != ZLAF_OK) {
        release_optical_drive(item.cd_device, QStringLiteral("direct CD playback"));
        err_out = QStringLiteral("Unrecoverable CD read error at LBA %1 (%2); direct CD playback stopped without error concealment.")
                      .arg(item.start_lba)
                      .arg(QString::fromUtf8(derr));
        return false;
    }

    zlaf_audio_stream_config_t cfg{};
    const QByteArray hw_u8 = device_key_.trimmed().toUtf8();
    cfg.device_hw_id = hw_u8.isEmpty() ? nullptr : hw_u8.constData();
    cfg.sample_rate = 44100;
    cfg.channels = 2;
    cfg.sample_width = 2;
    cfg.exclusive_bitperfect = exclusive_ ? 1 : 0;
    cfg.buffer_ms = 320;

    zlaf_audio_stream_state_t st_info{};
    char aerr[512]{};
    if (zlaf_audio_stream_open(&cfg, &audio_stream_, &st_info, aerr, sizeof(aerr)) != ZLAF_OK || !audio_stream_) {
        release_optical_drive(item.cd_device, QStringLiteral("direct CD playback"));
        err_out = aerr[0] ? QString::fromUtf8(aerr) : QStringLiteral("Failed opening audio endpoint for CD playback.");
        return false;
    }

    claimed_cd_device_ = item.cd_device;
    const QString active_dev = st_info.active_device_name[0] ? QString::fromUtf8(st_info.active_device_name) : QStringLiteral("System default output");
    if (st_info.active_bitperfect) {
        last_output_status_ = QStringLiteral("Exclusive (bit-perfect): 44100 Hz / 16-bit -> %1 (%2)")
                                  .arg(active_dev, QString::fromUtf8(st_info.backend_label));
    } else {
        last_output_status_ = QStringLiteral("Shared: 44100 Hz -> %1 (%2; OS mixer active; not bit-perfect)")
                                  .arg(active_dev, QString::fromUtf8(st_info.backend_label));
    }
    const bool bypass_dsp = exclusive_ || cd_dsp_bypass_;
    zlaf_audio_stream_set_volume(audio_stream_, bypass_dsp ? 1.0f : static_cast<float>(volume_));

    meta_out.sample_rate = 44100;
    meta_out.channels = 2;
    meta_out.sample_width = 2;
    meta_out.duration_sec = static_cast<double>(item.sectors) / 75.0;
    meta_out.mode_label = cd_use_c2_ ? QStringLiteral("Audio CD (16-bit C2)") : QStringLiteral("Audio CD (16-bit)");
    meta_out.tags[QStringLiteral("title")] = item.title.isEmpty()
                                                 ? QStringLiteral("Track %1").arg(item.track_number, 2, 10, QLatin1Char('0'))
                                                 : item.title;
    meta_out.tags[QStringLiteral("artist")] = item.artist;
    meta_out.tags[QStringLiteral("album")] = item.album;
    meta_out.tags[QStringLiteral("year")] = item.year;
    meta_out.art_bytes = item.art_bytes;

    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        active_pcm_ = prime_pcm;
        stream_fatal_error_.clear();
    }

    played_frames_.store(0);
    seek_target_frame_.store(-1);
    stream_abort_.store(false);
    stream_eof_.store(false);
    playing_.store(true);
    paused_.store(false);

    const int32_t start_lba = item.start_lba;
    const int32_t total_sectors = item.sectors;
    const bool use_c2 = cd_use_c2_;

    feeder_thread_ = std::jthread([this, dev_u8, start_lba, total_sectors, use_c2]() {
        constexpr uint64_t kFramesPerSector = 588;
        const uint64_t total_frames = static_cast<uint64_t>(total_sectors) * kFramesPerSector;
        uint64_t cursor_frame = 0;
        std::vector<uint8_t> sec_buf(16 * ZLAF_CD_SECTOR_BYTES);
        std::vector<uint8_t> c2_buf(16 * ZLAF_CD_C2_BYTES);

        while (!stream_abort_.load(std::memory_order_relaxed)) {
            const int64_t seek_req = seek_target_frame_.exchange(-1);
            if (seek_req >= 0) {
                cursor_frame = std::min<uint64_t>(static_cast<uint64_t>(seek_req), total_frames);
                cursor_frame = (cursor_frame / kFramesPerSector) * kFramesPerSector;
                played_frames_.store(cursor_frame, std::memory_order_relaxed);
            }
            if (paused_.load(std::memory_order_relaxed)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                continue;
            }
            const int32_t rel_sec = static_cast<int32_t>(cursor_frame / kFramesPerSector);
            if (rel_sec >= total_sectors) {
                if (loop_mode_ == QStringLiteral("one") && total_sectors > 0) {
                    cursor_frame = 0;
                    played_frames_.store(0, std::memory_order_relaxed);
                    continue;
                }
                stream_eof_.store(true);
                break;
            }
            const int32_t take_sec = std::min<int32_t>(16, total_sectors - rel_sec);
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
                    if (c2_buf[bi] != 0) { rc = ZLAF_ERR_IO; break; }
                }
            }
            if (rc != ZLAF_OK) {
                std::lock_guard<std::mutex> lk(pcm_mutex_);
                stream_fatal_error_ = std::string("Unrecoverable CD sector read error at LBA ") +
                                      std::to_string(start_lba + rel_sec) +
                                      "; direct CD playback stopped without concealment.";
                stream_abort_.store(true);
                break;
            }

            const size_t chunk_bytes = static_cast<size_t>(take_sec) * ZLAF_CD_SECTOR_BYTES;
            {
                std::lock_guard<std::mutex> lk(pcm_mutex_);
                active_pcm_.assign(sec_buf.data(), sec_buf.data() + chunk_bytes);
            }

            size_t written_bytes = 0;
            while (written_bytes < chunk_bytes && !stream_abort_.load(std::memory_order_relaxed) && !paused_.load(std::memory_order_relaxed)) {
                size_t wb = 0;
                zlaf_audio_stream_write_pcm(audio_stream_, sec_buf.data() + written_bytes, chunk_bytes - written_bytes, &wb);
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
    emit changed();
}

void MediaController::stop() {
    const bool was_active = (audio_stream_ != nullptr) || has_job(QStringLiteral("DecodeTrack"));
    cancel_job(QStringLiteral("DecodeTrack"));
    stop_playback_stream();
    played_frames_.store(0);
    if (was_active) {
        emit status(QStringLiteral("Playback stopped."));
    }
    emit changed();
}

int MediaController::choose_next_index(int delta, bool auto_advance) const {
    if (!queue_ || queue_->items.empty()) return -1;
    const int n = static_cast<int>(queue_->items.size());
    if (shuffle_ && n > 1) {
        int pick = current_index_;
        for (int tries = 0; tries < 8 && pick == current_index_; ++tries) {
            pick = QRandomGenerator::global()->bounded(n);
        }
        return pick;
    }
    int next = (current_index_ < 0) ? 0 : (current_index_ + delta);
    if (next >= 0 && next < n) return next;
    if (loop_mode_ == QStringLiteral("all") || !auto_advance) {
        if (loop_mode_ == QStringLiteral("all")) {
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
    volume_ = std::clamp(pct, 0, 100) / 100.0;
    if (audio_stream_) {
        const bool bypass = exclusive_ || (current_item_.is_cd_track && cd_dsp_bypass_);
        zlaf_audio_stream_set_volume(audio_stream_, bypass ? 1.0f : static_cast<float>(volume_));
    }
    emit changed();
}

void MediaController::toggle_shuffle() {
    shuffle_ = !shuffle_;
    emit status(shuffle_ ? QStringLiteral("Shuffle enabled.") : QStringLiteral("Shuffle disabled."));
    emit changed();
}

void MediaController::cycle_loop_mode() {
    if (loop_mode_ == QStringLiteral("off")) loop_mode_ = QStringLiteral("all");
    else if (loop_mode_ == QStringLiteral("all")) loop_mode_ = QStringLiteral("one");
    else loop_mode_ = QStringLiteral("off");
    emit status(QStringLiteral("Loop mode: %1").arg(loop_mode_));
    emit changed();
}

void MediaController::set_output_Routing(const QString &device_key, const QString &device_label, bool exclusive) {
    const bool changed_route = (device_key_ != device_key) || (exclusive_ != exclusive);
    device_key_ = device_key;
    device_label_ = device_label;
    exclusive_ = exclusive;

    const QString disp = device_label_.trimmed().isEmpty() ? QStringLiteral("System default output") : device_label_;
    if (!audio_stream_) {
        if (exclusive_) {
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
    eq_enabled_ = enabled;
    eq_gains_db_ = gains_db;
}

void MediaController::set_cd_playback_options(bool use_c2, bool dsp_bypass) {
    cd_use_c2_ = use_c2;
    cd_dsp_bypass_ = dsp_bypass;
    if (audio_stream_ && current_item_.is_cd_track) {
        const bool bypass = exclusive_ || cd_dsp_bypass_;
        zlaf_audio_stream_set_volume(audio_stream_, bypass ? 1.0f : static_cast<float>(volume_));
    }
    emit changed();
}

bool MediaController::uses_cd_device(const QString &device) const {
    if (device.isEmpty()) return false;
    return audio_stream_ != nullptr &&
           current_item_.is_cd_track &&
           normalize_optical_device_id(current_item_.cd_device) == normalize_optical_device_id(device);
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

    /* Live 15-band dBFS FFT spectrum computation via native C++23 zlaf_compute_spectrum_levels */
    if (playing_.load() && current_meta_.sample_rate >= 40 && current_meta_.channels > 0 && current_meta_.sample_width > 0) {
        const uint16_t ch = current_meta_.channels;
        const uint16_t sw = current_meta_.sample_width;
        const size_t frame_bytes = static_cast<size_t>(ch) * sw;
        std::vector<float> win;
        size_t win_frames = 0;
        {
            std::lock_guard<std::mutex> lk(pcm_mutex_);
            const size_t total_f = active_pcm_.size() / frame_bytes;
            if (total_f >= 64) {
                size_t start_f = current_item_.is_cd_track
                                     ? 0
                                     : std::min<size_t>(static_cast<size_t>(played_frames_.load()), total_f - 64);
                win_frames = std::min<size_t>(2048, total_f - start_f);
                win.resize(win_frames * ch);
                const uint8_t *base = active_pcm_.data() + start_f * frame_bytes;
                for (size_t i = 0; i < win_frames * ch; ++i) {
                    win[i] = static_cast<float>(read_pcm_norm(base + i * sw, sw));
                }
            }
        }
        if (win_frames >= 64) {
            int32_t raw_levels[ZLAF_SPECTRUM_BANDS]{};
            if (zlaf_compute_spectrum_levels(win.data(), win_frames, ch, current_meta_.sample_rate, -72.0, raw_levels) == ZLAF_OK) {
                std::array<int, 15> arr{};
                for (size_t i = 0; i < 15; ++i) arr[i] = std::clamp<int>(raw_levels[i], 0, 100);
                emit spectrum_updated(arr);
            }
        }
    }

    emit changed();
}

bool MediaController::shutdown() {
    closing_ = true;
    stop_playback_stream();
    cancel_jobs();
    const auto active = jobs_.values();
    jobs_.clear();
    for (const auto &aj : active) {
        if (aj.thread) {
            aj.thread->disconnect();
            aj.thread->wait();
            delete aj.thread;
        }
    }
    return true;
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
    stop();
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
    worker_ = th;
    connect(th, &QThread::finished, this, [this, th, holder]() {
        if (worker_ == th) worker_ = nullptr;
        th->deleteLater();
        if (stopping_) {
            emit stopped();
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
        QThread *w = worker_;
        worker_ = nullptr;
        w->disconnect();
        w->wait();
        delete w;
    }
    return true;
}

} // namespace zlaf::qt
