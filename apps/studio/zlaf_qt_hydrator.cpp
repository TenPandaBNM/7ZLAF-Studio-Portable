#include "zlaf_qt_hydrator.hpp"

#include "zlaf/zlaf_core.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <cstdio>
#include <cstring>
#include <vector>

namespace zlaf::qt {

MetadataHydrator::MetadataHydrator(QObject *parent)
    : QObject(parent) {}

uint64_t MetadataHydrator::begin_session() {
    ++generation_;
    return generation_;
}

void MetadataHydrator::bump_generation() {
    ++generation_;
}

bool MetadataHydrator::upgrade_field(HydratedField &field, const QString &value, MetaProvenance rank) {
    const QString v = value.trimmed();
    if (rank == MetaProvenance::UserEdited) {
        const bool changed = (field.value != v) || (field.rank != MetaProvenance::UserEdited);
        field.value = v;
        field.rank = MetaProvenance::UserEdited;
        return changed;
    }
    if (v.isEmpty()) return false;
    /* UserEdited accepts further UserEdited updates (live typing) but never auto sources. */
    if (field.rank == MetaProvenance::UserEdited) {
        return false;
    }
    if (static_cast<int>(rank) < static_cast<int>(field.rank)) return false;
    if (field.value == v && field.rank == rank) return false;
    field.value = v;
    field.rank = rank;
    return true;
}

bool MetadataHydrator::upgrade_art(
    HydratedArtwork &art,
    const QByteArray &bytes,
    const QString &source,
    MetaProvenance rank
) {
    if (bytes.isEmpty()) return false;
    if (art.rank == MetaProvenance::UserEdited && rank != MetaProvenance::UserEdited) return false;
    if (static_cast<int>(rank) < static_cast<int>(art.rank)) return false;
    if (static_cast<int>(rank) == static_cast<int>(art.rank) && !art.bytes.isEmpty() &&
        rank != MetaProvenance::UserEdited) {
        return false;
    }
    art.bytes = bytes;
    art.source = source;
    art.rank = rank;
    return true;
}

HydratedTrackMeta MetadataHydrator::hydrate_from_local(const QString &path, uint64_t generation_id) {
    HydratedTrackMeta out;
    out.generation_id = generation_id;
    if (generation_id != generation_) return out;

    const TrackMetadataInfo info = inspect_audio_tags_and_art(path);
    const QFileInfo fi(path);
    upgrade_field(out.title, fi.completeBaseName(), MetaProvenance::FilenameHeuristic);

    auto take_tag = [&](const char *key, HydratedField &field) {
        const QString v = info.tags.value(QString::fromLatin1(key)).trimmed();
        if (!v.isEmpty()) {
            upgrade_field(field, v, MetaProvenance::EmbeddedTags);
        }
    };
    take_tag("title", out.title);
    take_tag("artist", out.artist);
    take_tag("album", out.album);
    take_tag("year", out.year);
    if (out.year.value.isEmpty()) {
        take_tag("date", out.year);
    }

    if (!info.art_bytes.isEmpty()) {
        const MetaProvenance r =
            info.art_source.contains(QStringLiteral("Folder"), Qt::CaseInsensitive) ||
                    info.art_source.contains(QStringLiteral("7zart"), Qt::CaseInsensitive)
                ? MetaProvenance::FolderArtHeuristic
                : MetaProvenance::EmbeddedTags;
        upgrade_art(out.art, info.art_bytes, info.art_source, r);
    } else {
        const QString sibling = QDir(fi.absolutePath()).filePath(QStringLiteral("cover.7zart"));
        if (QFileInfo::exists(sibling)) {
            uint8_t *pix = nullptr;
            size_t pix_len = 0;
            char mime[32]{};
            int32_t w = 0, h = 0;
            const QByteArray u8 = sibling.toUtf8();
            if (zlaf_decode_7zart_file(u8.constData(), &pix, &pix_len, mime, sizeof(mime), &w, &h) == ZLAF_OK &&
                pix && pix_len > 0) {
                upgrade_art(
                    out.art,
                    QByteArray(reinterpret_cast<const char *>(pix), static_cast<int>(pix_len)),
                    QStringLiteral("Sidecar 7ZART: cover.7zart"),
                    MetaProvenance::FolderArtHeuristic
                );
                zlaf_free_buffer(pix);
            }
        }
    }
    return out;
}

bool MetadataHydrator::merge_online(
    HydratedTrackMeta &target,
    const OnlineMetadataCandidate &cand,
    const QByteArray &art_bytes,
    uint64_t generation_id
) {
    if (generation_id != generation_ || target.generation_id != generation_id) return false;
    bool changed = false;
    changed |= upgrade_field(target.title, cand.title, MetaProvenance::OnlineLookup);
    changed |= upgrade_field(target.artist, cand.artist, MetaProvenance::OnlineLookup);
    changed |= upgrade_field(target.album, cand.album, MetaProvenance::OnlineLookup);
    changed |= upgrade_field(target.year, cand.year, MetaProvenance::OnlineLookup);
    if (!art_bytes.isEmpty()) {
        changed |= upgrade_art(
            target.art, art_bytes, cand.source + QStringLiteral(" art"), MetaProvenance::OnlineLookup
        );
    }
    return changed;
}

void MetadataHydrator::mark_user_edited(
    HydratedTrackMeta &target,
    bool title,
    bool artist,
    bool album,
    bool year,
    bool art
) {
    if (title) target.title.rank = MetaProvenance::UserEdited;
    if (artist) target.artist.rank = MetaProvenance::UserEdited;
    if (album) target.album.rank = MetaProvenance::UserEdited;
    if (year) target.year.rank = MetaProvenance::UserEdited;
    if (art) target.art.rank = MetaProvenance::UserEdited;
}

QString sha256_hex_of(const QByteArray &bytes) {
    if (bytes.isEmpty()) return {};
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QByteArray encode_cover_7zart_bytes(const QByteArray &image_bytes) {
    if (image_bytes.isEmpty()) return {};
    const uint32_t sr = 48000;
    const uint16_t ch = 1;
    const uint16_t sw = 2;
    std::vector<uint8_t> pcm(static_cast<size_t>(ch) * sw, 0);
    zlaf_encode_options_t opts{};
    opts.backend = ZLAF_BACKEND_V6_POTATO;
    opts.artwork_data = reinterpret_cast<const uint8_t *>(image_bytes.constData());
    opts.artwork_len = static_cast<size_t>(image_bytes.size());
    uint8_t *out = nullptr;
    size_t out_len = 0;
    if (zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), ch, sw, sr, &opts, &out, &out_len, nullptr) != ZLAF_OK ||
        !out || out_len < 40) {
        zlaf_free_buffer(out);
        return {};
    }
    const uint32_t tlen =
        static_cast<uint32_t>(out[32]) |
        (static_cast<uint32_t>(out[33]) << 8) |
        (static_cast<uint32_t>(out[34]) << 16) |
        (static_cast<uint32_t>(out[35]) << 24);
    const uint32_t alen =
        static_cast<uint32_t>(out[36]) |
        (static_cast<uint32_t>(out[37]) << 8) |
        (static_cast<uint32_t>(out[38]) << 16) |
        (static_cast<uint32_t>(out[39]) << 24);
    QByteArray art;
    if (alen > 0 && 40ull + tlen + alen <= out_len) {
        art = QByteArray(reinterpret_cast<const char *>(out + 40 + tlen), static_cast<int>(alen));
    }
    zlaf_free_buffer(out);
    return art;
}

QString write_sidecar_7zart(
    const QString &output_dir,
    const QByteArray &image_bytes,
    const QString &album_hint,
    QString *error_out
) {
    if (image_bytes.isEmpty()) {
        if (error_out) *error_out = QStringLiteral("No artwork bytes");
        return {};
    }
    QDir dir(output_dir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        if (error_out) *error_out = QStringLiteral("Cannot create output folder");
        return {};
    }
    const QByteArray encoded = encode_cover_7zart_bytes(image_bytes);
    if (encoded.isEmpty()) {
        if (error_out) *error_out = QStringLiteral("Failed to encode 7ZART sidecar");
        return {};
    }
    const QString new_sha = sha256_hex_of(encoded);
    QString basename = QStringLiteral("cover.7zart");
    QString path = dir.filePath(basename);
    if (QFileInfo::exists(path)) {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            const QString old_sha = sha256_hex_of(f.readAll());
            f.close();
            if (old_sha == new_sha) {
                return basename;
            }
        }
        char sanitized[160]{};
        const QByteArray album_u8 = album_hint.trimmed().toUtf8();
        if (zlaf_sanitize_path_component(
                album_u8.isEmpty() ? "album" : album_u8.constData(), sanitized, sizeof(sanitized)
            ) != ZLAF_OK ||
            sanitized[0] == '\0') {
            std::snprintf(sanitized, sizeof(sanitized), "album");
        }
        const QString stem = [sanitized]() {
            const QString candidate = QString::fromUtf8(sanitized) + QStringLiteral("_cover.7zart");
            return (zlaf_validate_art_filename(candidate.toUtf8().constData()) == ZLAF_OK)
                ? QString::fromUtf8(sanitized)
                : QStringLiteral("album");
        }();
        basename = stem + QStringLiteral("_cover.7zart");
        path = dir.filePath(basename);
        if (QFileInfo::exists(path)) {
            QFile f2(path);
            if (f2.open(QIODevice::ReadOnly)) {
                if (sha256_hex_of(f2.readAll()) == new_sha) {
                    return basename;
                }
            }
            bool found_slot = false;
            for (int suffix = 2; suffix <= 999; ++suffix) {
                const QString cand_base = QStringLiteral("%1_cover_%2.7zart").arg(stem).arg(suffix);
                if (zlaf_validate_art_filename(cand_base.toUtf8().constData()) != ZLAF_OK) {
                    continue;
                }
                const QString cand_path = dir.filePath(cand_base);
                if (!QFileInfo::exists(cand_path)) {
                    basename = cand_base;
                    path = cand_path;
                    found_slot = true;
                    break;
                }
                QFile fn(cand_path);
                if (fn.open(QIODevice::ReadOnly) && sha256_hex_of(fn.readAll()) == new_sha) {
                    return cand_base;
                }
            }
            if (!found_slot) {
                if (error_out) *error_out = QStringLiteral("Exhausted unique sidecar cover filenames in %1").arg(output_dir);
                return {};
            }
        }
    }
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly)) {
        if (error_out) *error_out = QStringLiteral("Cannot write %1").arg(basename);
        return {};
    }
    if (sf.write(encoded) != encoded.size() || !sf.commit()) {
        if (error_out) *error_out = QStringLiteral("Atomic write failed for %1").arg(basename);
        return {};
    }
    return basename;
}

} // namespace zlaf::qt
