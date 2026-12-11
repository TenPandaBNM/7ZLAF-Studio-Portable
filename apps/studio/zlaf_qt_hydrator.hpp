#pragma once

#include "zlaf_qt_media.hpp"

#include <QByteArray>
#include <QObject>
#include <QString>
#include <cstdint>
#include <functional>
#include <optional>

namespace zlaf::qt {

enum class MetaProvenance : int {
    Empty = 0,
    FilenameHeuristic = 1,
    FolderArtHeuristic = 2,
    EmbeddedTags = 3,
    CdTextToc = 3, /* same rank as embedded */
    OnlineLookup = 4,
    UserEdited = 5
};

struct HydratedField {
    QString value;
    MetaProvenance rank = MetaProvenance::Empty;
};

struct HydratedArtwork {
    QByteArray bytes;
    QString source; /* human label */
    MetaProvenance rank = MetaProvenance::Empty;
};

struct HydratedTrackMeta {
    HydratedField title;
    HydratedField artist;
    HydratedField album;
    HydratedField year;
    HydratedArtwork art;
    uint64_t generation_id = 0;
};

/**
 * Shared tag/art hydration with provenance ranks and generation-token isolation
 * for CD Ripper, Single Track, and Batch Converter.
 */
class MetadataHydrator : public QObject {
    Q_OBJECT
public:
    explicit MetadataHydrator(QObject *parent = nullptr);

    uint64_t begin_session();
    uint64_t current_generation() const { return generation_; }
    void bump_generation();

    /** Seed from local probe (filename / embedded / folder / cover.7zart). */
    HydratedTrackMeta hydrate_from_local(const QString &path, uint64_t generation_id);

    /** Merge online candidate without blanking higher/equal existing non-empty values; never overwrite UserEdited. */
    bool merge_online(
        HydratedTrackMeta &target,
        const OnlineMetadataCandidate &cand,
        const QByteArray &art_bytes,
        uint64_t generation_id
    );

    /** Mark fields the user edited so automatic fills skip them. */
    void mark_user_edited(HydratedTrackMeta &target, bool title, bool artist, bool album, bool year, bool art);

    static bool upgrade_field(HydratedField &field, const QString &value, MetaProvenance rank);
    static bool upgrade_art(HydratedArtwork &art, const QByteArray &bytes, const QString &source, MetaProvenance rank);

private:
    uint64_t generation_ = 0;
};

/** Encode raw image bytes to the same 7ZART-LZMA2 buffer the encoder embeds (for sidecar writes). */
QByteArray encode_cover_7zart_bytes(const QByteArray &image_bytes);

/** SHA-256 hex of bytes (empty on failure). */
QString sha256_hex_of(const QByteArray &bytes);

/**
 * Write cover.7zart (or album-prefixed) atomically with SHA dedupe.
 * Returns basename written (for art_file) or empty on failure.
 */
QString write_sidecar_7zart(
    const QString &output_dir,
    const QByteArray &image_bytes,
    const QString &album_hint,
    QString *error_out = nullptr
);

} // namespace zlaf::qt
