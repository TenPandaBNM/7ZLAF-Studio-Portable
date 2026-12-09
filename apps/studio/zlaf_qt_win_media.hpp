#pragma once

#include "zlaf_qt_media.hpp"

#include <QAbstractNativeEventFilter>
#include <QByteArray>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <cstdint>
#include <memory>

namespace zlaf::qt {

class WindowsMediaIntegration : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    WindowsMediaIntegration(QWidget *window, MediaController *media);
    ~WindowsMediaIntegration() override;

    void close();

    bool eventFilter(QObject *watched, QEvent *event) override;
    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

signals:
    void command_queued(const QString &command, qulonglong wparam, qlonglong lparam);

private slots:
    void dispatch_command(const QString &command, qulonglong wparam, qlonglong lparam);
    void on_track_loaded(const QueueItem &item, const TrackMetadataInfo &meta);
    void refresh();

private:
    void report_once(const QString &message);

    QWidget *window_ = nullptr;
    MediaController *media_ = nullptr;
    QTimer *timer_ = nullptr;
    bool closed_ = false;
    bool active_ = false;
    QSet<QString> reported_messages_;

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace zlaf::qt
