#pragma once

/* Player readout formatters (Python format_size_metrics / codec_line parity).
 * Not linked into test_lib7zlaf — golden-string CTest would require moving fmt_size_auto
 * and friends into lib7zlaf or a small shared test helper library. */

#include "zlaf_qt_media.hpp"

namespace zlaf::qt {

QString fmt_size_auto(uint64_t num_bytes);
QString format_channel_layout_label(uint16_t channels);
QString format_sample_rate_readout(uint32_t sample_rate_hz);
QString join_middle_dots(const QStringList &parts);

QString format_track_codec_line(const TrackMetadataInfo &meta, bool is_7zlaf_track);
QString format_track_size_metrics(const TrackMetadataInfo &meta);

void enrich_track_file_metrics(TrackMetadataInfo &info, const QString &path);
void finalize_track_derived_metrics(TrackMetadataInfo &info);

} // namespace zlaf::qt