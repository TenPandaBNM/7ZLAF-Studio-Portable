#include "zlaf_qt_hydrator.hpp"
#include "logic/studio_hydrator.hpp"

#include <span>

namespace zlaf::qt {

namespace {

zlaf::studio::MetaProvenance to_studio_rank(MetaProvenance r) {
    return static_cast<zlaf::studio::MetaProvenance>(static_cast<int>(r));
}

MetaProvenance to_qt_rank(zlaf::studio::MetaProvenance r) {
    return static_cast<MetaProvenance>(static_cast<int>(r));
}

} // namespace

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
    zlaf::studio::HydratedField sf{field.value.toUtf8().toStdString(), to_studio_rank(field.rank)};
    const bool changed = zlaf::studio::MetadataHydrator::upgrade_field(
        sf, value.toUtf8().toStdString(), to_studio_rank(rank)
    );
    if (changed) {
        field.value = QString::fromUtf8(sf.value.c_str());
        field.rank = to_qt_rank(sf.rank);
    }
    return changed;
}

bool MetadataHydrator::upgrade_art(
    HydratedArtwork &art,
    const QByteArray &bytes,
    const QString &source,
    MetaProvenance rank
) {
    zlaf::studio::HydratedArtwork sa;
    sa.bytes.assign(
        reinterpret_cast<const uint8_t *>(art.bytes.constData()),
        reinterpret_cast<const uint8_t *>(art.bytes.constData()) + art.bytes.size()
    );
    sa.source = art.source.toUtf8().toStdString();
    sa.rank = to_studio_rank(art.rank);
    const std::span<const uint8_t> sp(
        reinterpret_cast<const uint8_t *>(bytes.constData()),
        static_cast<size_t>(bytes.size())
    );
    const bool changed = zlaf::studio::MetadataHydrator::upgrade_art(
        sa, sp, source.toUtf8().toStdString(), to_studio_rank(rank)
    );
    if (changed) {
        art.bytes = QByteArray(reinterpret_cast<const char *>(sa.bytes.data()), static_cast<qsizetype>(sa.bytes.size()));
        art.source = QString::fromUtf8(sa.source.c_str());
        art.rank = to_qt_rank(sa.rank);
    }
    return changed;
}

HydratedTrackMeta MetadataHydrator::hydrate_from_local(const QString &path, uint64_t generation_id) {
    HydratedTrackMeta out;
    out.generation_id = generation_id;
    if (generation_id != generation_) return out;

    zlaf::studio::MetadataHydrator core;
    uint64_t g = 0;
    while (g < generation_) g = core.begin_session();
    const auto sm = core.hydrate_from_local(path.toUtf8().toStdString(), generation_id);
    out.title = {QString::fromUtf8(sm.title.value.c_str()), to_qt_rank(sm.title.rank)};
    out.artist = {QString::fromUtf8(sm.artist.value.c_str()), to_qt_rank(sm.artist.rank)};
    out.album = {QString::fromUtf8(sm.album.value.c_str()), to_qt_rank(sm.album.rank)};
    out.year = {QString::fromUtf8(sm.year.value.c_str()), to_qt_rank(sm.year.rank)};
    out.art.bytes = QByteArray(reinterpret_cast<const char *>(sm.art.bytes.data()), static_cast<qsizetype>(sm.art.bytes.size()));
    out.art.source = QString::fromUtf8(sm.art.source.c_str());
    out.art.rank = to_qt_rank(sm.art.rank);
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
    const std::span<const uint8_t> sp(
        reinterpret_cast<const uint8_t *>(bytes.constData()),
        static_cast<size_t>(bytes.size())
    );
    return QString::fromLatin1(zlaf::studio::sha256_hex_of(sp).c_str());
}

QByteArray encode_cover_7zart_bytes(const QByteArray &image_bytes) {
    const std::span<const uint8_t> sp(
        reinterpret_cast<const uint8_t *>(image_bytes.constData()),
        static_cast<size_t>(image_bytes.size())
    );
    const auto out = zlaf::studio::encode_cover_7zart_bytes(sp);
    return QByteArray(reinterpret_cast<const char *>(out.data()), static_cast<qsizetype>(out.size()));
}

QString write_sidecar_7zart(
    const QString &output_dir,
    const QByteArray &image_bytes,
    const QString &album_hint,
    QString *error_out
) {
    const std::span<const uint8_t> sp(
        reinterpret_cast<const uint8_t *>(image_bytes.constData()),
        static_cast<size_t>(image_bytes.size())
    );
    std::string err;
    const std::string base = zlaf::studio::write_sidecar_7zart(
        output_dir.toUtf8().toStdString(),
        sp,
        album_hint.toUtf8().toStdString(),
        error_out ? &err : nullptr
    );
    if (error_out && !err.empty()) {
        *error_out = QString::fromUtf8(err.c_str());
    }
    return QString::fromUtf8(base.c_str());
}

} // namespace zlaf::qt
