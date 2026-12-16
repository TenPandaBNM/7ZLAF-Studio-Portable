#include "zlaf_qt_track_readout.hpp"
#include "logic/studio_track_readout.hpp"

namespace zlaf::qt {

namespace {

zlaf::studio::TrackMetadataInfo to_studio_meta(const TrackMetadataInfo &in) {
    zlaf::studio::TrackMetadataInfo out;
    out.sample_rate = in.sample_rate;
    out.channels = in.channels;
    out.sample_width = in.sample_width;
    out.bits_per_sample = in.bits_per_sample;
    out.num_frames = in.num_frames;
    out.duration_sec = in.duration_sec;
    out.mode_label = in.mode_label.toUtf8().toStdString();
    out.encoder_generation = in.encoder_generation.toUtf8().toStdString();
    out.encoder_backend = in.encoder_backend.toUtf8().toStdString();
    out.encoder_mode = in.encoder_mode.toUtf8().toStdString();
    out.container_version = in.container_version.toUtf8().toStdString();
    out.container_version_num = in.container_version_num;
    for (auto it = in.tags.begin(); it != in.tags.end(); ++it) {
        out.tags[it.key().toUtf8().toStdString()] = it.value().toUtf8().toStdString();
    }
    out.art_bytes.assign(
        reinterpret_cast<const uint8_t *>(in.art_bytes.constData()),
        reinterpret_cast<const uint8_t *>(in.art_bytes.constData()) + in.art_bytes.size()
    );
    out.art_source = in.art_source.toUtf8().toStdString();
    out.art_codec = in.art_codec.toUtf8().toStdString();
    out.art_provenance = in.art_provenance.toUtf8().toStdString();
    out.raw_pcm_bytes = in.raw_pcm_bytes;
    out.file_total_bytes = in.file_total_bytes;
    out.compressed_audio_bytes = in.compressed_audio_bytes;
    out.metadata_art_bytes = in.metadata_art_bytes;
    out.art_stored_bytes = in.art_stored_bytes;
    out.art_orig_bytes = in.art_orig_bytes;
    out.effective_kbps = in.effective_kbps;
    out.compression_ratio_pct = in.compression_ratio_pct;
    out.source_path = in.source_path.toUtf8().toStdString();
    return out;
}

void copy_back_studio_metrics(const zlaf::studio::TrackMetadataInfo &src, TrackMetadataInfo &dst) {
    dst.bits_per_sample = src.bits_per_sample;
    dst.raw_pcm_bytes = src.raw_pcm_bytes;
    dst.file_total_bytes = src.file_total_bytes;
    dst.compressed_audio_bytes = src.compressed_audio_bytes;
    dst.metadata_art_bytes = src.metadata_art_bytes;
    dst.art_stored_bytes = src.art_stored_bytes;
    dst.art_orig_bytes = src.art_orig_bytes;
    dst.effective_kbps = src.effective_kbps;
    dst.compression_ratio_pct = src.compression_ratio_pct;
    dst.container_version = QString::fromUtf8(src.container_version.c_str());
    dst.container_version_num = src.container_version_num;
    dst.art_codec = QString::fromUtf8(src.art_codec.c_str());
    dst.art_provenance = QString::fromUtf8(src.art_provenance.c_str());
    dst.source_path = QString::fromUtf8(src.source_path.c_str());
}

} // namespace

QString fmt_size_auto(uint64_t num_bytes) {
    return QString::fromUtf8(zlaf::studio::fmt_size_auto(num_bytes).c_str());
}

QString format_channel_layout_label(uint16_t channels) {
    return QString::fromUtf8(zlaf::studio::format_channel_layout_label(channels).c_str());
}

QString format_sample_rate_readout(uint32_t sample_rate_hz) {
    return QString::fromUtf8(zlaf::studio::format_sample_rate_readout(sample_rate_hz).c_str());
}

QString join_middle_dots(const QStringList &parts) {
    std::vector<std::string> vec;
    vec.reserve(static_cast<size_t>(parts.size()));
    for (const QString &p : parts) {
        vec.push_back(p.toUtf8().toStdString());
    }
    return QString::fromUtf8(zlaf::studio::join_middle_dots(vec).c_str());
}

QString format_track_codec_line(const TrackMetadataInfo &meta, bool is_7zlaf_track) {
    return QString::fromUtf8(zlaf::studio::format_track_codec_line(to_studio_meta(meta), is_7zlaf_track).c_str());
}

QString format_track_size_metrics(const TrackMetadataInfo &meta) {
    return QString::fromUtf8(zlaf::studio::format_track_size_metrics(to_studio_meta(meta)).c_str());
}

void finalize_track_derived_metrics(TrackMetadataInfo &info) {
    auto s = to_studio_meta(info);
    zlaf::studio::finalize_track_derived_metrics(s);
    copy_back_studio_metrics(s, info);
}

void enrich_track_file_metrics(TrackMetadataInfo &info, const QString &path) {
    auto s = to_studio_meta(info);
    zlaf::studio::enrich_track_file_metrics(s, path.toUtf8().toStdString());
    copy_back_studio_metrics(s, info);
}

} // namespace zlaf::qt
