#include "zlaf_qt_encoder_log.hpp"

#include <QMetaObject>
#include <QThread>

namespace zlaf::qt {

namespace {

const char *phase_name(zlaf_encode_phase_t p) {
    switch (p) {
    case ZLAF_PHASE_PROBE: return "PROBE";
    case ZLAF_PHASE_CONFIG: return "CONFIG";
    case ZLAF_PHASE_METADATA_ART: return "METADATA_ART";
    case ZLAF_PHASE_STREAM: return "STREAM";
    case ZLAF_PHASE_VERIFY: return "VERIFY";
    case ZLAF_PHASE_PUBLISH: return "PUBLISH";
    case ZLAF_PHASE_WARN: return "WARN";
    default: return "PHASE";
    }
}

} // namespace

EncoderLogSink::EncoderLogSink(QObject *parent)
    : QObject(parent) {
    flush_timer_ = new QTimer(this);
    flush_timer_->setInterval(40); /* 25 Hz while active */
    connect(flush_timer_, &QTimer::timeout, this, &EncoderLogSink::flush);
}

EncoderLogSink::~EncoderLogSink() {
    if (flush_timer_) {
        flush_timer_->stop();
    }
    if (QThread::currentThread() == thread()) {
        flush();
    }
}

void EncoderLogSink::set_output(QPlainTextEdit *edit) {
    edit_ = edit;
    if (edit_) {
        edit_->setMaximumBlockCount(5000);
        edit_->setReadOnly(true);
    }
}

void EncoderLogSink::set_diagnostics_sink(std::function<void(const QString &)> sink) {
    diag_ = std::move(sink);
}

void EncoderLogSink::event_trampoline(const zlaf_encode_progress_event_t *event, void *user_data) {
    if (!user_data) return;
    static_cast<EncoderLogSink *>(user_data)->push_event(event);
}

void EncoderLogSink::push_event(const zlaf_encode_progress_event_t *event) {
    /* Reject undersized events so we never read past the caller's POD layout. */
    if (!event || event->struct_size < sizeof(zlaf_encode_progress_event_t)) return;
    EncoderLogEntry e;
    e.phase = event->phase;
    e.progress_01 = event->progress_01;
    e.message = QString::fromUtf8(event->message);
    QStringList parts;
    if (event->phase == ZLAF_PHASE_STREAM || event->phase == ZLAF_PHASE_PUBLISH) {
        if (event->pcm_bytes_read > 0) {
            parts << QStringLiteral("pcm=%1").arg(event->pcm_bytes_read);
        }
        if (event->compressed_bytes_written > 0) {
            parts << QStringLiteral("out=%1").arg(event->compressed_bytes_written);
        }
        if (event->compression_ratio > 0.0) {
            parts << QStringLiteral("ratio=%1").arg(event->compression_ratio, 0, 'f', 3);
        }
        if (event->bitrate_kbps > 0.0) {
            parts << QStringLiteral("%1 kbps").arg(event->bitrate_kbps, 0, 'f', 1);
        }
        if (event->realtime_x > 0.0) {
            parts << QStringLiteral("%1x").arg(event->realtime_x, 0, 'f', 2);
        }
        if (event->payload_sha256_hex[0]) {
            parts << QStringLiteral("sha=%1").arg(QString::fromLatin1(event->payload_sha256_hex).left(12));
        }
    } else if (event->phase == ZLAF_PHASE_CONFIG) {
        parts << QString::fromUtf8(event->profile_generation);
        parts << QStringLiteral("workers=%1").arg(event->worker_threads);
        parts << QStringLiteral("dict=%1").arg(event->dict_size_bytes);
    } else if (event->phase == ZLAF_PHASE_METADATA_ART) {
        parts << QString::fromUtf8(event->artwork_mode);
        if (event->sidecar_filename[0]) {
            parts << QString::fromUtf8(event->sidecar_filename);
        }
    } else if (event->phase == ZLAF_PHASE_PROBE) {
        parts << QStringLiteral("%1 Hz").arg(event->sample_rate);
        parts << QStringLiteral("%1-bit").arg(event->bits_per_sample);
        parts << QStringLiteral("%1ch").arg(event->channels);
    }
    e.detail = parts.join(QStringLiteral(" "));

    bool should_start_timer = false;
    {
        QMutexLocker lk(&mutex_);
        should_start_timer = queue_.isEmpty();
        if (queue_.size() >= kMaxQueued) {
            queue_.remove(0, queue_.size() - kMaxQueued / 2);
        }
        queue_.push_back(std::move(e));
    }
    if (should_start_timer && flush_timer_) {
        QMetaObject::invokeMethod(flush_timer_, QOverload<>::of(&QTimer::start), Qt::QueuedConnection);
    }
}

void EncoderLogSink::clear() {
    {
        QMutexLocker lk(&mutex_);
        queue_.clear();
    }
    if (flush_timer_ && QThread::currentThread() == thread()) {
        flush_timer_->stop();
    }
    if (edit_) edit_->clear();
}

QString EncoderLogSink::format_entry(const EncoderLogEntry &e) const {
    const int pct = static_cast<int>(e.progress_01 * 100.0f + 0.5f);
    QString line = QStringLiteral("[%1 %2%] %3")
                       .arg(QLatin1String(phase_name(e.phase)))
                       .arg(pct, 3, 10, QLatin1Char(' '))
                       .arg(e.message);
    if (!e.detail.isEmpty()) {
        line += QStringLiteral(" | ");
        line += e.detail;
    }
    return line;
}

void EncoderLogSink::flush() {
    QVector<EncoderLogEntry> batch;
    {
        QMutexLocker lk(&mutex_);
        if (queue_.isEmpty()) {
            if (flush_timer_ && flush_timer_->isActive()) {
                flush_timer_->stop();
            }
            return;
        }
        batch.swap(queue_);
    }
    for (const EncoderLogEntry &e : batch) {
        const QString line = format_entry(e);
        if (edit_) {
            /* appendPlainText already inserts at end; avoid setTextCursor focus/selection theft. */
            edit_->appendPlainText(line);
        }
        if (diag_) {
            diag_(line);
        }
    }
}

} // namespace zlaf::qt
