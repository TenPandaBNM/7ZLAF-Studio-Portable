#include "zlaf_qt_encoder_log.hpp"
#include "logic/studio_encoder_log.hpp"

#include <QMetaObject>
#include <QThread>

namespace zlaf::qt {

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
    if (!event || event->struct_size < sizeof(zlaf_encode_progress_event_t)) return;
    zlaf::studio::EncoderLogBuffer tmp;
    tmp.push_event(event);
    const auto drained = tmp.drain();
    if (drained.empty()) return;

    EncoderLogEntry e;
    e.phase = drained.front().phase;
    e.progress_01 = drained.front().progress_01;
    e.message = QString::fromUtf8(drained.front().message.c_str());
    e.detail = QString::fromUtf8(drained.front().detail.c_str());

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
    zlaf::studio::EncoderLogEntry se;
    se.phase = e.phase;
    se.progress_01 = e.progress_01;
    se.message = e.message.toUtf8().toStdString();
    se.detail = e.detail.toUtf8().toStdString();
    return QString::fromUtf8(zlaf::studio::EncoderLogBuffer::format_entry(se).c_str());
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
            edit_->appendPlainText(line);
        }
        if (diag_) {
            diag_(line);
        }
    }
}

} // namespace zlaf::qt
