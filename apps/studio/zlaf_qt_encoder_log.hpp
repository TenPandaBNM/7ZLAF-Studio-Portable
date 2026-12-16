#pragma once

#include "zlaf/zlaf_core.h"

#include <QMutex>
#include <QObject>
#include <QPlainTextEdit>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVector>

#include <functional>

namespace zlaf::qt {

struct EncoderLogEntry {
    zlaf_encode_phase_t phase = ZLAF_PHASE_PROBE;
    float progress_01 = 0.0f;
    QString message;
    QString detail;
};

/**
 * Thread-safe ring queue for zlaf_encode_progress_event_t, flushed on the GUI
 * thread at 25 Hz into a block-capped QPlainTextEdit and optional diagnostics sink.
 */
class EncoderLogSink : public QObject {
    Q_OBJECT
public:
    explicit EncoderLogSink(QObject *parent = nullptr);
    ~EncoderLogSink() override;

    void set_output(QPlainTextEdit *edit);
    void set_diagnostics_sink(std::function<void(const QString &)> sink);

    /** Deep-copy event fields; safe to call from encode worker threads. */
    void push_event(const zlaf_encode_progress_event_t *event);

    /** C-callback trampoline: user_data must be EncoderLogSink*. */
    static void event_trampoline(const zlaf_encode_progress_event_t *event, void *user_data);

    void clear();
    void flush();

private:
    QString format_entry(const EncoderLogEntry &e) const;

    QPointer<QPlainTextEdit> edit_;
    std::function<void(const QString &)> diag_;
    QTimer *flush_timer_ = nullptr;
    QMutex mutex_;
    QVector<EncoderLogEntry> queue_;
    static constexpr int kMaxQueued = 2048;
};

} // namespace zlaf::qt
