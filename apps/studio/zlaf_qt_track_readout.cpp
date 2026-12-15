#include "zlaf_qt_track_readout.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <cmath>
#include <cstring>

namespace zlaf::qt {

namespace {

uint32_t read_le_u32(const unsigned char *p) noexcept {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool parse_7zlaf_header_lengths(const QByteArray &prefix, int *out_version, uint32_t *out_tag_len, uint32_t *out_art_len) {
    if (prefix.size() < 40) return false;
    if (std::memcmp(prefix.constData(), "7ZLAF", 5) != 0) return false;
    const int ver = static_cast<unsigned char>(prefix[5]);
    if (out_version) *out_version = ver;
    if (ver == 5) {
        if (out_tag_len) *out_tag_len = read_le_u32(reinterpret_cast<const unsigned char *>(prefix.constData()) + 32);
        if (out_art_len) *out_art_len = read_le_u32(reinterpret_cast<const unsigned char *>(prefix.constData()) + 36);
        return true;
    }
    return false;
}

QString extension_codec_hint(const QString &path) {
    const QString ext = QFileInfo(path).suffix().trimmed();
    if (ext.isEmpty()) return {};
    return ext.toUpper();
}

} // namespace

QString fmt_size_auto(uint64_t num_bytes) {
    const double b = static_cast<double>(num_bytes < 0 ? 0 : num_bytes);
    if (b >= 1024.0 * 1024.0) {
        return QStringLiteral("%1 MB").arg(b / (1024.0 * 1024.0), 0, 'f', 2);
    }
    if (b >= 1024.0) {
        return QStringLiteral("%1 KB").arg(b / 1024.0, 0, 'f', 1);
    }
    return QStringLiteral("%1 B").arg(static_cast<qulonglong>(num_bytes));
}

QString format_channel_layout_label(uint16_t channels) {
    switch (channels) {
    case 0:
        return {};
    case 1:
        return QStringLiteral("Mono");
    case 2:
        return QStringLiteral("Stereo");
    default:
        return QStringLiteral("%1 ch").arg(channels);
    }
}

QString format_sample_rate_readout(uint32_t sample_rate_hz) {
    if (sample_rate_hz == 0) return {};
    if (sample_rate_hz % 1000 == 0) {
        return QStringLiteral("%1 kHz").arg(static_cast<double>(sample_rate_hz) / 1000.0, 0, 'f', 1);
    }
    if (sample_rate_hz >= 1000) {
        return QStringLiteral("%1 kHz").arg(static_cast<double>(sample_rate_hz) / 1000.0, 0, 'f', 1);
    }
    return QStringLiteral("%1 Hz").arg(sample_rate_hz);
}

QString join_middle_dots(const QStringList &parts) {
    QStringList kept;
    kept.reserve(parts.size());
    for (const QString &p : parts) {
        const QString t = p.trimmed();
        if (!t.isEmpty()) kept.push_back(t);
    }
    return kept.join(QStringLiteral(" \u00b7 "));
}

QString format_track_codec_line(const TrackMetadataInfo &meta, bool is_7zlaf_track) {
    QStringList parts;
    if (is_7zlaf_track) {
        if (!meta.container_version.trimmed().isEmpty()) {
            parts << QStringLiteral("7ZLAF %1").arg(meta.container_version.trimmed());
        } else {
            parts << QStringLiteral("7ZLAF");
        }
    }

    if (!meta.mode_label.trimmed().isEmpty()) {
        parts << meta.mode_label.trimmed();
    } else if (!meta.encoder_generation.trimmed().isEmpty() || !meta.encoder_mode.trimmed().isEmpty()) {
        QString prov = meta.encoder_generation.trimmed();
        const QString mode =
            !meta.encoder_mode.trimmed().isEmpty() ? meta.encoder_mode.trimmed() : meta.encoder_backend.trimmed();
        if (!mode.isEmpty()) {
            prov = prov.isEmpty() ? mode : QStringLiteral("%1 \u00b7 %2").arg(prov, mode);
        }
        if (!prov.isEmpty()) parts << prov;
    } else if (!is_7zlaf_track) {
        const QString ext_hint = extension_codec_hint(meta.source_path);
        if (!ext_hint.isEmpty()) parts << ext_hint;
    }

    QStringList pcm_spec;
    const QString rate = format_sample_rate_readout(meta.sample_rate);
    if (!rate.isEmpty()) pcm_spec << rate;
    const uint16_t bits = meta.bits_per_sample ? meta.bits_per_sample
                                               : static_cast<uint16_t>(meta.sample_width ? meta.sample_width * 8 : 0);
    if (bits > 0) pcm_spec << QStringLiteral("%1-bit").arg(bits);
    const QString ch = format_channel_layout_label(meta.channels);
    if (!ch.isEmpty()) pcm_spec << ch;
    if (!pcm_spec.isEmpty()) {
        parts << pcm_spec.join(QStringLiteral(" / "));
    }

    return join_middle_dots(parts);
}

QString format_track_size_metrics(const TrackMetadataInfo &meta) {
    uint64_t pcm_b = meta.raw_pcm_bytes;
    if (pcm_b == 0 && meta.num_frames > 0 && meta.channels > 0 && meta.sample_width > 0) {
        pcm_b = meta.num_frames * static_cast<uint64_t>(meta.channels) * static_cast<uint64_t>(meta.sample_width);
    }

    uint64_t aud_b = meta.compressed_audio_bytes;
    QString aud_str;
    if (pcm_b > 0 && aud_b > 0) {
        const double sav = (1.0 - static_cast<double>(aud_b) / static_cast<double>(pcm_b)) * 100.0;
        if (std::abs(sav) < 0.05) {
            aud_str = QStringLiteral("Audio: %1 PCM (Uncompressed)").arg(fmt_size_auto(pcm_b));
        } else {
            aud_str = QStringLiteral("Audio: %1 \u2192 %2 (%3%)")
                          .arg(fmt_size_auto(pcm_b), fmt_size_auto(aud_b))
                          .arg(-sav, 0, 'f', 1);
        }
    } else if (pcm_b > 0) {
        aud_str = QStringLiteral("Audio: %1 PCM").arg(fmt_size_auto(pcm_b));
    } else {
        aud_str = QStringLiteral("Audio: \u2014");
    }

    const QByteArray art_raw = meta.art_bytes;
    uint64_t art_stored = meta.art_stored_bytes;
    if (art_stored == 0 && !art_raw.isEmpty()) art_stored = static_cast<uint64_t>(art_raw.size());
    uint64_t art_orig = meta.art_orig_bytes;
    if (art_orig == 0 && !art_raw.isEmpty()) art_orig = static_cast<uint64_t>(art_raw.size());

    QString art_codec = meta.art_codec.trimmed();
    if (art_codec.isEmpty()) art_codec = meta.tags.value(QStringLiteral("art_codec")).trimmed();

    QString art_str;
    if (art_raw.isEmpty() && art_stored <= 0) {
        art_str = QStringLiteral("Art: None");
    } else {
        const QString lbl = !art_codec.isEmpty()
                                ? art_codec
                                : (!meta.art_source.trimmed().isEmpty() ? meta.art_source.trimmed() : QStringLiteral("Img"));
        if (art_orig > art_stored && art_stored > 0) {
            const double art_sav = (1.0 - static_cast<double>(art_stored) / static_cast<double>(art_orig)) * 100.0;
            art_str = QStringLiteral("Art [%1]: %2 \u2192 %3 (-%4%)")
                          .arg(lbl, fmt_size_auto(art_orig), fmt_size_auto(art_stored))
                          .arg(art_sav, 0, 'f', 1);
        } else if (art_stored > 0) {
            art_str = QStringLiteral("Art [%1]: %2").arg(lbl, fmt_size_auto(art_stored));
        } else {
            art_str = QStringLiteral("Art [%1]: %2").arg(lbl, fmt_size_auto(static_cast<uint64_t>(art_raw.size())));
        }
    }

    QString line = QStringLiteral("%1   |   %2").arg(aud_str, art_str);
    if (meta.effective_kbps > 0.5) {
        line += QStringLiteral("   |   %1 kbps").arg(meta.effective_kbps, 0, 'f', 1);
    }
    if (!meta.art_provenance.trimmed().isEmpty() && art_raw.isEmpty() && art_stored > 0) {
        line += QStringLiteral("   |   %1").arg(meta.art_provenance.trimmed());
    }
    return line;
}

void finalize_track_derived_metrics(TrackMetadataInfo &info) {
    if (info.bits_per_sample == 0 && info.sample_width > 0) {
        info.bits_per_sample = static_cast<uint16_t>(info.sample_width * 8);
    }
    if (info.raw_pcm_bytes == 0 && info.num_frames > 0 && info.channels > 0 && info.sample_width > 0) {
        info.raw_pcm_bytes =
            info.num_frames * static_cast<uint64_t>(info.channels) * static_cast<uint64_t>(info.sample_width);
    }
    if (info.compression_ratio_pct == 0.0 && info.raw_pcm_bytes > 0 && info.compressed_audio_bytes > 0) {
        info.compression_ratio_pct =
            (1.0 - static_cast<double>(info.compressed_audio_bytes) / static_cast<double>(info.raw_pcm_bytes)) * 100.0;
    }
    if (info.effective_kbps <= 0.0 && info.compressed_audio_bytes > 0 && info.duration_sec > 0.0) {
        info.effective_kbps =
            (static_cast<double>(info.compressed_audio_bytes) * 8.0) / info.duration_sec / 1000.0;
    }
}

void enrich_track_file_metrics(TrackMetadataInfo &info, const QString &path) {
    info.source_path = path;
    const QFileInfo fi(path);
    if (!fi.exists()) {
        finalize_track_derived_metrics(info);
        return;
    }

    info.file_total_bytes = static_cast<uint64_t>(fi.size());

    const bool is_7zlaf = fi.suffix().compare(QStringLiteral("7zlaf"), Qt::CaseInsensitive) == 0;
    if (is_7zlaf) {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray prefix = f.read(64);
            int ver = 0;
            uint32_t tlen = 0;
            uint32_t alen = 0;
            if (parse_7zlaf_header_lengths(prefix, &ver, &tlen, &alen)) {
                info.metadata_art_bytes = tlen;
                info.art_stored_bytes = alen;
                if (ver == 5) {
                    const uint64_t total = info.file_total_bytes;
                    const uint64_t tag_art = static_cast<uint64_t>(tlen) + static_cast<uint64_t>(alen);
                    /* Match Python decode_7zlaf v5 meta (file size minus tag + art payloads only). */
                    info.compressed_audio_bytes = total > tag_art ? total - tag_art : 0;
                }
                if (info.container_version.trimmed().isEmpty()) {
                    info.container_version = QStringLiteral("v%1").arg(ver);
                }
                info.container_version_num = static_cast<uint32_t>(ver);
            }
        }
        if (info.encoder_generation.compare(QStringLiteral("V6"), Qt::CaseInsensitive) == 0) {
            info.container_version = QStringLiteral("v6");
        }

        QString sidecar_path;
        const QString art_file = info.tags.value(QStringLiteral("art_file")).trimmed();
        if (!art_file.isEmpty()) {
            const QByteArray art_u8 = art_file.toUtf8();
            if (zlaf_validate_art_filename(art_u8.constData()) == ZLAF_OK) {
                const QString cand = fi.absoluteDir().absoluteFilePath(art_file);
                const QFileInfo cand_fi(cand);
                if (cand_fi.exists() && cand_fi.isFile() &&
                    QFileInfo(cand_fi.canonicalFilePath()).absolutePath() ==
                        QFileInfo(fi.absolutePath()).canonicalFilePath()) {
                    sidecar_path = cand;
                }
            }
        }
        if (sidecar_path.isEmpty()) {
            sidecar_path = fi.absoluteDir().absoluteFilePath(fi.completeBaseName() + QStringLiteral(".7zart"));
        }
        const QFileInfo sidecar_fi(sidecar_path);
        if (sidecar_fi.exists() && sidecar_fi.isFile()) {
            const uint64_t sc_size = static_cast<uint64_t>(sidecar_fi.size());
            if (info.art_bytes.isEmpty() && sc_size > 0) {
                info.art_stored_bytes = sc_size;
                info.art_provenance =
                    QStringLiteral("Sidecar 7ZART: %1 (%2)").arg(sidecar_fi.fileName(), fmt_size_auto(sc_size));
                if (info.art_codec.isEmpty()) info.art_codec = QStringLiteral("7ZART");
            } else if (sc_size > 0 && info.art_stored_bytes == 0) {
                info.art_provenance =
                    QStringLiteral("Sidecar 7ZART: %1 (%2)").arg(sidecar_fi.fileName(), fmt_size_auto(sc_size));
            }
        }
    } else if (info.compressed_audio_bytes == 0) {
        info.compressed_audio_bytes = info.file_total_bytes;
    }

    if (info.art_orig_bytes == 0) {
        const QString tag_orig = info.tags.value(QStringLiteral("art_orig_bytes")).trimmed();
        if (!tag_orig.isEmpty()) {
            bool ok = false;
            const qulonglong v = tag_orig.toULongLong(&ok);
            if (ok) info.art_orig_bytes = static_cast<uint64_t>(v);
        }
    }
    if (info.art_codec.isEmpty()) {
        info.art_codec = info.tags.value(QStringLiteral("art_codec")).trimmed();
    }

    finalize_track_derived_metrics(info);
}

} // namespace zlaf::qt